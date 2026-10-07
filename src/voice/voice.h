/*
 * voice.h - Voice commands module (owner: Noah)
 *
 * Listens on the USB microphone and spots the keywords "follow me", "stay"
 * and "stop".
 */
#ifndef VOICE_VOICE_H
#define VOICE_VOICE_H

#include "common/mailbox.h"

typedef struct {
    mailbox_t *behaviour_out; /* publishes voice_to_behaviour_t */
} voice_io_t;

/* Store the mailbox and open the microphone. Returns 0 on success, -1 on failure. */
int voice_init(const voice_io_t *io);

/* Spawn the voice thread. Returns 0 on success, -1 on failure. */
int voice_start(void);

/* Stop the thread. */
void voice_stop(void);

/* Close the microphone. Safe to call even if init failed. */
void voice_cleanup(void);

#endif /* VOICE_VOICE_H */
