/*
 * ps5-cec2pad - is the console's own interface in front (home screen or PS menu)?
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef C2P_FRONT_H
#define C2P_FRONT_H

#include <stdbool.h>
#include <stdint.h>

void front_open(void);
/* True while the home screen or the PS menu has the remote. False when that cannot
 * be told, so that a failure here never stops the remote in an app. Every change is
 * logged. */
bool front_is_system(uint64_t now);
void front_close(void);

#endif
