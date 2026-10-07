/*
 * voice_to_behaviour.h - Voice -> Behaviour
 *
 * A recognised voice command.
 * Event interface: Voice publishes only when it hears a command.
 * Behaviour decides whether to act on it (e.g. ignore low confidence, or
 * anything but STOP while the motors are loud).
 */
#ifndef INTERFACES_VOICE_TO_BEHAVIOUR_H
#define INTERFACES_VOICE_TO_BEHAVIOUR_H

#include <stdint.h>

typedef enum {
    VOICE_CMD_NONE = 0, /* zero value: no command */
    VOICE_CMD_FOLLOW,   /* "follow me": follow whoever is centred */
    VOICE_CMD_STAY,     /* "stay": stop following, balance in place */
    VOICE_CMD_STOP,     /* "stop": zero speed immediately */
} voice_command_t;

typedef struct {
    uint64_t timestamp_ns; /* time_now_ns() when the command was heard */
    voice_command_t command;
    float confidence;      /* 0..1 from the keyword spotter */
} voice_to_behaviour_t;

static inline const char *voice_command_name(voice_command_t cmd)
{
    switch (cmd) {
    case VOICE_CMD_NONE:
        return "NONE";
    case VOICE_CMD_FOLLOW:
        return "FOLLOW";
    case VOICE_CMD_STAY:
        return "STAY";
    case VOICE_CMD_STOP:
        return "STOP";
    }
    return "?";
}

#endif /* INTERFACES_VOICE_TO_BEHAVIOUR_H */
