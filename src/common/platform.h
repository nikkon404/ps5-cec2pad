/*
 * ps5-cec2pad - process start-up shared by the probe and the bridge.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef C2P_PLATFORM_H
#define C2P_PLATFORM_H

#include <stdbool.h>

#define C2P_STOP_FILE "/data/cec2pad/stop"

/* The name in process lists, at most 19 characters. pldmgr lists what ends in .elf. */
void process_name(const char *name);

/* Hold the lock shared by both ELFs until the process ends. False: another one
 * is running, or the lock cannot be taken. */
bool instance_lock(void);

/* Signals and a leftover stop file. Call once the lock is held. */
void stop_setup(void);
/* True once a signal came or the stop file appeared. */
bool stop_requested(void);
/* The same as a signal. */
void stop_now(void);

/* Credentials, libSceMbus, user service and pad service, in DevLoop's order.
 * Every return code is logged. False when the pad service did not start. */
bool platform_init(void);
/* libSceMbus, once platform_init succeeded. */
void *platform_mbus(void);

#endif
