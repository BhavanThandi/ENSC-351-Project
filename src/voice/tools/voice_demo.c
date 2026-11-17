/* Exercise the real voice producer with a mailbox reader and no other modules. */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>

#include "common/time_util.h"
#include "interfaces/voice_to_behaviour.h"
#include "voice/voice.h"

static volatile sig_atomic_t quit;

static void on_signal(int signal_number)
{
    (void)signal_number;
    quit = 1;
}

int main(int argc, char **argv)
{
    if (argc > 2) {
        fprintf(stderr, "Usage: %s [ALSA device]\n", argv[0]);
        return 1;
    }
    const char *device = argc == 2 ? argv[1] : "hw:1,0";
    if (setenv("ROBOT_VOICE_DEVICE", device, 1) != 0) {
        perror("setenv");
        return 1;
    }
    struct sigaction action = { .sa_handler = on_signal };
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGINT, &action, NULL) != 0 || sigaction(SIGTERM, &action, NULL) != 0) {
        perror("sigaction");
        return 1;
    }

    mailbox_t mailbox;
    if (mailbox_init(&mailbox, sizeof(voice_to_behaviour_t)) != 0) {
        fprintf(stderr, "Could not initialize the voice mailbox.\n");
        return 1;
    }

    const voice_io_t io = { .behaviour_out = &mailbox };
    int result = 1;
    if (voice_init(&io) == 0 && voice_start() == 0) {
        printf("Listening on %s. Say follow me, stay, or stop. Ctrl+C exits.\n", device);
        fflush(stdout);
        uint32_t sequence = 0;
        voice_to_behaviour_t event;
        while (!quit) {
            bool running = voice_is_running();
            if (mailbox_read_latest(&mailbox, &event, &sequence, NULL)) {
                printf("voice_to_behaviour: %s (seq=%u, confidence=%.3g)\n",
                       voice_command_name(event.command), (unsigned int)sequence,
                       (double)event.confidence);
                fflush(stdout);
            }
            if (!running) {
                break;
            }
            time_sleep_ms(20);
        }
        result = quit ? 0 : 1;
    }

    voice_stop();
    voice_cleanup();
    mailbox_destroy(&mailbox);
    return result;
}
