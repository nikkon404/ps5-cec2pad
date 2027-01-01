/*
 * ps5-cec2pad - which controllers the kernel log says are connected.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Pure text parsing with no PS5 headers, so the host tests cover it: this is
 * part of what keeps the bridge quiet while a real controller is in use.
 *
 * Line formats, from these sources and since seen on 14.40 (docs/FINDINGS.md):
 *   SCE_MBUS_EVENT_DEVICE_ADDED [DeviceId:0x..][type:1][subType:22]...
 *       griches/PS5_DevLoop payload/main.c (klog_device_added),
 *       seregonwar/SplashDown src/psbutton.c
 *   SCE_MBUS_EVENT_DEVICE_REMOVED [DeviceId:0x..]...
 *       MoHadiShibli/Control4Free tests/device_id_test.c (PS4)
 *   "[CIM]  Pad..." then rows "[CIM] [0] 0x<device> 0x<user> ..."
 *       griches/PS5_DevLoop tools/ps5loop.py (other_pads)
 */
#ifndef C2P_CONTROLLERS_H
#define C2P_CONTROLLERS_H

#include <stdbool.h>
#include <stdint.h>

/* The subType of the virtual pad's DEVICE_ADDED line (DevLoop, firmware 13.60). */
#define CTL_VIRTUAL_SUBTYPE 22
#define CTL_MAX 16

/* Every line this project writes to klog carries this. The parser skips such
 * lines, or the bridge would read its own log back as events. */
#define CTL_OWN_TAG "cec2pad: "

typedef enum ctl_event_type
{
    CTL_NONE,
    CTL_ADDED,
    CTL_REMOVED,
    CTL_TABLE_HEADER,
    CTL_TABLE_ROW
} ctl_event_type;

typedef struct ctl_event
{
    ctl_event_type type;
    uint64_t device_id; /* 0 when the line names none */
    int subtype;        /* -1 when the line names none */
} ctl_event;

typedef struct ctl_tracker
{
    uint64_t own; /* the virtual pad's id, 0 when there is none */
    uint64_t others[CTL_MAX];
    int other_count;
    bool own_removed;
    unsigned tables; /* complete controller tables read */
    bool in_table;
    int table_rows;
    uint64_t table[CTL_MAX];
    int table_count;
    /* Added, but not in any table yet. bridge-001.log (14.40): a controller that has
     * no user yet is missing from the table, so its absence there proves nothing. */
    uint64_t pending[CTL_MAX];
    int pending_count;
} ctl_tracker;

typedef enum ctl_presence
{
    CTL_UNKNOWN,  /* the log has said nothing yet: it only speaks on a change */
    CTL_ALONE,    /* a table was read and nothing else is connected */
    CTL_CONNECTED /* another controller is connected */
} ctl_presence;

ctl_event ctl_parse(const char *line);

void ctl_init(ctl_tracker *tracker);
ctl_presence ctl_others(const ctl_tracker *tracker);
ctl_event ctl_feed(ctl_tracker *tracker, const char *line);
/* Call when no more rows are coming: a table that was being read is complete. */
void ctl_quiet(ctl_tracker *tracker);
/* Name the virtual pad (0: none), so that it is not counted as another one. */
void ctl_set_own(ctl_tracker *tracker, uint64_t device_id);
/* Forget the others, when the pad service itself says that none is connected. */
void ctl_forget_others(ctl_tracker *tracker);

#endif
