/*
 * balance.h - Balance and Motors module (owner: Bhavan)
 *
 * Reads the IMU and wheel encoders, runs the complementary filter and the
 * cascaded PID, and drives the motors and the camera tilt servo.
 *
 * Runs as a high-priority SCHED_FIFO real-time thread on Linux.
 *
 * Porting to the R5F core is a stretch goal. To keep that possible, the rest
 * of the system only talks to Balance through the two mailboxes below. If the
 * loop moves to the R5F, this API stays the same and balance.c becomes a thin
 * RPMsg bridge: forward each behaviour_to_balance_t to the R5F, and publish
 * each balance_to_behaviour_t that comes back.
 */
#ifndef BALANCE_BALANCE_H
#define BALANCE_BALANCE_H

#include "balance/balance_control.h"
#include "common/mailbox.h"

typedef struct {
    mailbox_t *cmd_in;     /* reads behaviour_to_balance_t */
    mailbox_t *status_out; /* publishes balance_to_behaviour_t */
} balance_io_t;

/* Store the mailboxes and set up hardware. Returns 0 on success, -1 on failure.
 * With ROBOT_DRIVE_ONLY=1 in the environment, Balance runs in drive-only mode
 * (no balancing; the robot must be on stabilizer wheels). */
int balance_init(const balance_io_t *io);

/* Use these gains instead of the balance_config.h defaults (for tuning; see
 * balance_demo). Call after balance_init() and before balance_start(). */
void balance_set_gains(const balance_gains_t *gains);

/* Spawn the balance thread. Returns 0 on success, -1 on failure. */
int balance_start(void);

/* Stop the thread and turn the motors off. */
void balance_stop(void);

/* Motors off now, from any thread, without stopping the balance thread. For
 * main.c's watchdog when the balance thread has hung. */
void balance_emergency_stop(void);

/* Release hardware. Safe to call even if init failed. */
void balance_cleanup(void);

#endif /* BALANCE_BALANCE_H */
