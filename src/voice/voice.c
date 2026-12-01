/*
 * Capture the USB microphone and publish recognized commands to Behaviour.
 * The audio pipeline uses the same settings as the standalone board test.
 */
#include "voice/voice.h"

#include <errno.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "common/module_thread.h"
#include "common/time_util.h"
#include "interfaces/voice_to_behaviour.h"

extern char **environ;

/* Thresholds from the bench test (docs/ms2/voice_bench.txt). With the worn wireless mic
 * "follow me" needs 1e-15 to catch every real one (1e-5: 6/10); with the mic close to
 * the mouth 1e-15 gave no false hits. 1e-20 fired on normal speech with a distant mic. */
static const char CAPTURE_COMMAND[] =
    "set -o pipefail\n"
    "for tool in arecord ffmpeg pocketsphinx_continuous; do\n"
    "    command -v \"$tool\" >/dev/null || { echo \"[voice] missing $tool\" >&2; exit 127; }\n"
    "done\n"
    "arecord -q -D \"$1\" -t raw -f S16_LE -r 48000 -c 1 |\n"
    "ffmpeg -nostdin -hide_banner -loglevel error "
    "-f s16le -ar 48000 -ac 1 -i pipe:0 "
    "-af highpass=f=80 -ar 16000 -ac 1 -f s16le pipe:1 |\n"
    "pocketsphinx_continuous -infile /dev/stdin -time yes -logfn \"$HOME/kws_board.log\" "
    "-kws <(printf '%s\\n' 'follow me /1e-15/' 'stay /1e-10/' 'stop /1e-10/')\n";

static voice_io_t s_io;
static module_thread_t s_thread;
static const char *s_device;

static voice_command_t select_command(char *line)
{
    /* The CLI can return multiple detections in one utterance. */
    voice_command_t command = VOICE_CMD_NONE;
    char *save = NULL;
    bool after_follow = false;
    for (const char *word = strtok_r(line, " \t\r", &save); word != NULL;
         word = strtok_r(NULL, " \t\r", &save)) {
        if (strcmp(word, "stop") == 0) {
            command = VOICE_CMD_STOP;
            break;
        }
        if (strcmp(word, "stay") == 0) {
            command = VOICE_CMD_STAY;
        }
        if (after_follow && strcmp(word, "me") == 0) {
            command = VOICE_CMD_FOLLOW;
        }
        after_follow = strcmp(word, "follow") == 0;
    }
    return command;
}

static void handle_result(char *line, voice_command_t *pending)
{
    /* Each hypothesis is followed by timed segments printed by -time yes. */
    char phrase[64];
    float start, end, confidence;
    char extra;
    if (sscanf(line, "%63[a-z ]%f%f%f %c", phrase, &start, &end, &confidence, &extra) != 4) {
        *pending = select_command(line);
        return;
    }
    if (select_command(phrase) != *pending || *pending == VOICE_CMD_NONE ||
        !isfinite(confidence) || confidence < 0.0f || confidence > 1.0f) {
        return;
    }
    const voice_to_behaviour_t event = {
        .timestamp_ns = time_now_ns(),
        .command = *pending,
        .confidence = confidence,
    };
    mailbox_publish(s_io.behaviour_out, &event);
    *pending = VOICE_CMD_NONE;
}

static int start_capture(pid_t *child)
{
    int output[2];
    if (pipe(output) < 0) {
        perror("[voice] pipe");
        return -1;
    }

    posix_spawn_file_actions_t actions;
    posix_spawnattr_t attributes;
    int rc = posix_spawn_file_actions_init(&actions);
    if (rc == 0) {
        rc = posix_spawnattr_init(&attributes);
        if (rc == 0) {
            rc = posix_spawn_file_actions_addclose(&actions, output[0]);
            if (rc == 0) rc = posix_spawn_file_actions_adddup2(&actions, output[1], STDOUT_FILENO);
            if (rc == 0 && output[1] != STDOUT_FILENO)
                rc = posix_spawn_file_actions_addclose(&actions, output[1]);
            if (rc == 0) rc = posix_spawnattr_setpgroup(&attributes, 0);
            if (rc == 0) rc = posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);
            if (rc == 0) {
                char *const argv[] = {
                    "bash", "-c", (char *)CAPTURE_COMMAND, "voice", (char *)s_device, NULL,
                };
                rc = posix_spawnp(child, argv[0], &actions, &attributes, argv, environ);
            }
            posix_spawnattr_destroy(&attributes);
        }
        posix_spawn_file_actions_destroy(&actions);
    }
    close(output[1]);
    if (rc != 0) {
        fprintf(stderr, "[voice] could not start capture: %s\n", strerror(rc));
        close(output[0]);
        return -1;
    }
    return output[0];
}

static void stop_capture(pid_t child)
{
    /* Signal every stage of the pipeline, including arecord. */
    kill(-child, SIGTERM);
    for (int attempt = 0; attempt < 10; ++attempt) {
        pid_t result = waitpid(child, NULL, WNOHANG);
        if (result == child || (result < 0 && errno != EINTR)) {
            return;
        }
        time_sleep_ms(25);
    }
    kill(-child, SIGKILL);
    while (waitpid(child, NULL, 0) < 0 && errno == EINTR) {
    }
}

static void *voice_loop(void *arg)
{
    (void)arg;

    pid_t child;
    int fd = start_capture(&child);
    if (fd < 0) {
        atomic_store(&s_thread.running, false);
        return NULL;
    }

    struct pollfd ready = { .fd = fd, .events = POLLIN };
    char line[256];
    size_t used = 0;
    voice_command_t pending = VOICE_CMD_NONE;

    /* Poll in short intervals so voice_stop can join even during silence. */
    while (module_thread_should_run(&s_thread)) {
        int status = poll(&ready, 1, 100);
        if (status == 0 || (status < 0 && errno == EINTR)) {
            continue;
        }
        if (status < 0) {
            perror("[voice] poll");
            break;
        }
        char byte;
        ssize_t count = read(fd, &byte, 1);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            break;
        }
        if (byte == '\n') {
            if (used < sizeof(line)) {
                line[used] = '\0';
                handle_result(line, &pending);
            }
            used = 0;
        } else if (used < sizeof(line)) {
            line[used++] = byte;
        }
    }

    if (module_thread_should_run(&s_thread)) {
        fprintf(stderr, "[voice] capture ended. Check the audio device and ~/kws_board.log.\n");
    }
    stop_capture(child);
    close(fd);
    atomic_store(&s_thread.running, false);
    return NULL;
}

int voice_init(const voice_io_t *io)
{
    if (io == NULL || io->behaviour_out == NULL) {
        fprintf(stderr, "[voice] init: missing mailbox\n");
        return -1;
    }
    s_io = *io;
    s_device = getenv("ROBOT_VOICE_DEVICE");
    return 0;
}

int voice_start(void)
{
    if (s_device == NULL || *s_device == '\0') {
        return 0; /* The host build can run without a microphone. */
    }
    return module_thread_start(&s_thread, "voice", voice_loop, NULL, 0);
}

void voice_stop(void)
{
    module_thread_stop(&s_thread);
}

bool voice_is_running(void)
{
    return module_thread_should_run(&s_thread);
}

void voice_cleanup(void)
{
    s_io = (voice_io_t){ 0 };
    s_device = NULL;
}
