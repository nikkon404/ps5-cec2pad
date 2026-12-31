/*
 * ps5-cec2pad - the virtual DualSense.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The call sequence, constants and neutral sample follow griches/PS5_DevLoop
 * payload/main.c (pad_open, pad_find_handle, pad_neutral, pad_insert, pad_close),
 * Copyright (C) 2026 Gary Riches, GPL-3.0-or-later, tested there on firmware 13.60
 * only. DevLoop credits SplashDown, Control4Free, OmniPad-PS5 and Ghostpad.
 *
 * Changed here: sceMbusDisconnectDevice is never resolved or called, the new
 * device's id is taken only from a line that names subType 22, and a failure at
 * any step removes the device.
 */
#include "vpad.h"

#include <dlfcn.h>
#include <string.h>
#include <unistd.h>

#include "../common/log.h"
#include "../common/pad_api.h"
#include "../common/platform.h"
#include "../mapping.h"

/* DevLoop: PS5LOOP_DEVICE_TYPE, PS5LOOP_UNASSIGNED_USER, PS5LOOP_ASSIGNMENT_PENDING. */
#define DEVICE_TYPE 3
#define UNASSIGNED_USER 1
#define ASSIGNMENT_PENDING 0x803b0006u
#define DEVICE_WAIT_MS 3000

/* DevLoop: mbus_bind. */
typedef int32_t (*mbus_bind_fn)(uint64_t device_id, int32_t user_id);

/* DevLoop, pad_neutral: "The service discards a sample whose orientation is not a
 * rotation." */
static void neutral(pad_data_t *data)
{
    memset(data, 0, sizeof(*data));
    data->lx = data->ly = data->rx = data->ry = 128;
    data->orientation[3] = 1.0f;
    data->acceleration[1] = 1.0f;
    data->connected = 1;
    data->connected_count = 1;
}

static int32_t insert(int32_t handle, uint32_t buttons)
{
    pad_data_t data;
    neutral(&data);
    data.buttons = buttons & ~C2P_BTN_INTERCEPTED;
    /* DevLoop, pad_hold: the triggers are read from their analog bytes. */
    data.l2 = (buttons & C2P_BTN_L2) != 0 ? 255 : 0;
    data.r2 = (buttons & C2P_BTN_R2) != 0 ? 255 : 0;
    data.timestamp = now_us();
    return scePadVirtualDeviceInsertData(handle, &data);
}

typedef struct search
{
    uint64_t device_id;
    bool ambiguous;
} search;

static void on_event(const ctl_event *event, void *context)
{
    search *const found = context;
    if (event->type != CTL_ADDED || event->subtype != CTL_VIRTUAL_SUBTYPE ||
        event->device_id == 0)
        return;
    if (found->device_id == 0)
        found->device_id = event->device_id;
    else if (found->device_id != event->device_id)
        found->ambiguous = true;
}

/* DevLoop, pad_find_handle: which value InsertData takes differs by firmware. On
 * 13.60 it was the device id. */
static int32_t find_handle(int32_t added, const add_device_param_t *param, uint64_t device_id)
{
    int32_t candidates[9];
    int count = 0;
    if (added > 0)
        candidates[count++] = added;
    for (int index = 0; index < 6; index++)
        if (param->unknown[index] > 0)
            candidates[count++] = param->unknown[index];
    candidates[count++] = (int32_t)(device_id & 0xffffffffu);
    if ((device_id >> 32) != 0)
        candidates[count++] = (int32_t)(device_id >> 32);
    for (int index = 0; index < count; index++)
    {
        const int32_t result = insert(candidates[index], 0);
        log_line("vpad: InsertData(0x%08x, neutral) = 0x%08x", (uint32_t)candidates[index],
                 (uint32_t)result);
        if (result == 0)
            return candidates[index];
    }
    return -1;
}

bool vpad_create(vpad *pad, klog_reader *klog, ctl_tracker *tracker)
{
    memset(pad, 0, sizeof(*pad));
    pad->handle = -1;

    const mbus_bind_fn bind =
        (mbus_bind_fn)dlsym(platform_mbus(), "sceMbusBindDeviceWithUserId");
    log_line("vpad: sceMbusBindDeviceWithUserId %s", bind != NULL ? "found" : "MISSING");
    if (bind == NULL)
        return false;

    int user = -1;
    const int asked = sceUserServiceGetForegroundUser(&user);
    log_line("vpad: sceUserServiceGetForegroundUser = 0x%08x, user 0x%08x", (uint32_t)asked,
             (uint32_t)user);
    if (asked != 0 || user <= UNASSIGNED_USER)
        return false;
    pad->user_id = user;

    /* Whatever is waiting in the log is older than the device. */
    if (!klog_reader_poll(klog, tracker, NULL, NULL) || tracker->other_count > 0)
    {
        log_line("vpad: not created: the log ended or a controller just connected");
        return false;
    }

    /* DevLoop: created for user 1 the device has no owner yet, and is then bound.
     * Created for the real user, 13.60 answers 0x803b0001 and makes nothing. */
    add_device_param_t param;
    memset(&param, 0, sizeof(param));
    param.size = (int32_t)sizeof(param);
    param.user_id = UNASSIGNED_USER;
    const int32_t added = scePadVirtualDeviceAddDevice(&param, DEVICE_TYPE);
    log_line("vpad: scePadVirtualDeviceAddDevice = 0x%08x%s", (uint32_t)added,
             (uint32_t)added == ASSIGNMENT_PENDING ? " (assignment pending, as on 13.60)" : "");
    log_line("vpad: AddDevice wrote %08x %08x %08x %08x %08x %08x", (uint32_t)param.unknown[0],
             (uint32_t)param.unknown[1], (uint32_t)param.unknown[2], (uint32_t)param.unknown[3],
             (uint32_t)param.unknown[4], (uint32_t)param.unknown[5]);

    search found = {0};
    uint64_t deadline = now_ms() + DEVICE_WAIT_MS;
    while (now_ms() < deadline)
    {
        const bool had = found.device_id != 0;
        if (!klog_reader_poll(klog, tracker, on_event, &found))
            break;
        /* Found: listen a little longer, in case a second device claims to be it. */
        if (!had && found.device_id != 0)
            deadline = now_ms() + 150;
        usleep(2000);
    }
    if (found.device_id == 0 || found.ambiguous)
    {
        /* Without a certain id nothing can be deleted safely: it might be someone
         * else's controller. */
        log_line("vpad: %s", found.ambiguous ? "two new virtual devices, cannot tell which is ours"
                                             : "no DEVICE_ADDED line with subType 22");
        if (added == 0 || (uint32_t)added == ASSIGNMENT_PENDING)
            log_line("vpad: a virtual device may be left behind: restart the console");
        return false;
    }
    pad->device_id = found.device_id;
    pad->exists = true;
    ctl_set_own(tracker, found.device_id);
    log_line("vpad: device 0x%llx", (unsigned long long)found.device_id);

    /* DevLoop: what choosing a profile on "Who's using this controller?" does. */
    const int32_t bound = bind(found.device_id, user);
    log_line("vpad: sceMbusBindDeviceWithUserId(0x%llx, 0x%08x) = 0x%08x",
             (unsigned long long)found.device_id, (uint32_t)user, (uint32_t)bound);
    if (bound == 0)
        pad->handle = find_handle(added, &param, found.device_id);
    if (pad->handle < 0)
    {
        log_line("vpad: not usable, removing it");
        vpad_remove(pad, tracker);
        return false;
    }
    return true;
}

int32_t vpad_insert(vpad *pad, uint32_t buttons)
{
    const int32_t result = insert(pad->handle, buttons);
    if (result != pad->last_insert)
        log_line("vpad: InsertData = 0x%08x", (uint32_t)result);
    pad->last_insert = result;
    return result;
}

void vpad_remove(vpad *pad, ctl_tracker *tracker)
{
    if (!pad->exists)
        return;
    if (tracker->own_removed)
        /* Its id could already belong to another controller. */
        log_line("vpad: the system already removed 0x%llx", (unsigned long long)pad->device_id);
    else
    {
        if (pad->handle >= 0)
        {
            /* More than one, so that a reader polling slowly still sees the release. */
            int32_t released = 0;
            for (int round = 0; round < 4; round++)
            {
                released = insert(pad->handle, 0);
                usleep(8000);
            }
            log_line("vpad: released all buttons = 0x%08x", (uint32_t)released);
        }
        /* DevLoop, pad_close: DeleteDevice takes InsertData's handle. */
        const int32_t handle =
            pad->handle >= 0 ? pad->handle : (int32_t)(pad->device_id & 0xffffffffu);
        const int32_t deleted = scePadVirtualDeviceDeleteDevice(handle);
        log_line("vpad: scePadVirtualDeviceDeleteDevice(0x%08x) = 0x%08x", (uint32_t)handle,
                 (uint32_t)deleted);
        if (deleted != 0)
            log_line("vpad: the device may be left behind: restart the console");
    }
    ctl_set_own(tracker, 0);
    memset(pad, 0, sizeof(*pad));
    pad->handle = -1;
}
