/*
 * ps5-cec2pad - the virtual DualSense.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef C2P_VPAD_H
#define C2P_VPAD_H

#include <stdbool.h>
#include <stdint.h>

#include "../common/klog_reader.h"

typedef struct vpad
{
    bool exists;        /* a device was created and its id is known */
    uint64_t device_id;
    int32_t handle;     /* what InsertData takes; negative until found */
    int user_id;
    int32_t last_insert;
} vpad;

/* Create a virtual pad and give it to the foreground user. On false nothing usable
 * exists, and whatever could be named was removed. */
bool vpad_create(vpad *pad, klog_reader *klog, ctl_tracker *tracker);
/* Hold these buttons (0: neutral). Returns InsertData's code. */
int32_t vpad_insert(vpad *pad, uint32_t buttons);
/* Release everything and delete the device. Does nothing if there is none. */
void vpad_remove(vpad *pad, ctl_tracker *tracker);

#endif
