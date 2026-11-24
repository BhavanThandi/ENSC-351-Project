/*
 * sd_notify.h - tell systemd how the robot is doing, without libsystemd.
 *
 * When `robot` runs as the systemd service in deploy/robot.service, systemd
 * sets NOTIFY_SOCKET. main.c sends "READY=1" once every module has started and
 * "WATCHDOG=1" twice a second while all modules are still publishing. If the
 * watchdog messages stop (a module hung, or the whole program froze) systemd
 * kills `robot` and starts it again (WatchdogSec / Restart=always).
 *
 * Outside systemd (NOTIFY_SOCKET unset) these calls do nothing.
 */
#ifndef COMMON_SD_NOTIFY_H
#define COMMON_SD_NOTIFY_H

#include <stdbool.h>

/* Send one notification such as "READY=1". Returns 0 if sent or not under
 * systemd, -1 on a send error. */
int sd_notify_send(const char *message);

/* True when running under systemd with a notify socket. */
bool sd_notify_available(void);

#endif /* COMMON_SD_NOTIFY_H */
