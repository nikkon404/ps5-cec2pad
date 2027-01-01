/*
 * ps5-cec2pad - which controllers the kernel log says are connected.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The DEVICE_ADDED parsing follows klog_device_added in griches/PS5_DevLoop
 * payload/main.c, Copyright (C) 2026 Gary Riches, GPL-3.0-or-later. The table
 * parsing follows other_pads in its tools/ps5loop.py.
 */
#include "controllers.h"

#include <stdlib.h>
#include <string.h>

/* An empty slot of the table (ps5loop.py, other_pads). */
#define EMPTY_SLOT UINT64_C(0xffffffffffffffff)

/* The number after "name:" or "name=", if the line has that name. */
static bool field(const char *line, const char *name, int base, uint64_t *value)
{
    const char *at = strstr(line, name);
    if (at == NULL)
        return false;
    at += strlen(name);
    while (*at == ' ' || *at == ':' || *at == '=')
        at++;
    char *end = NULL;
    *value = strtoull(at, &end, base);
    return end != at;
}

ctl_event ctl_parse(const char *line)
{
    ctl_event event = {.type = CTL_NONE, .device_id = 0, .subtype = -1};
    if (strstr(line, CTL_OWN_TAG) != NULL)
        return event;

    const char *table = strstr(line, "[CIM]");
    if (table != NULL)
    {
        table += strlen("[CIM]");
        while (*table == ' ')
            table++;
        if (strncmp(table, "Pad", 3) == 0)
        {
            event.type = CTL_TABLE_HEADER;
            return event;
        }
        /* "[0] 0x<device> 0x<user> ..." */
        if (*table != '[' || (table = strchr(table, ']')) == NULL)
            return event;
        table++;
        while (*table == ' ')
            table++;
        if (strncmp(table, "0x", 2) != 0)
            return event;
        event.type = CTL_TABLE_ROW;
        event.device_id = strtoull(table, NULL, 16);
        return event;
    }

    if (strstr(line, "DEVICE_ADDED") != NULL)
        event.type = CTL_ADDED;
    else if (strstr(line, "DEVICE_REMOVED") != NULL)
        event.type = CTL_REMOVED;
    else
        return event;
    uint64_t value = 0;
    if (field(line, "DeviceId", 16, &value) || field(line, "deviceId", 16, &value))
        event.device_id = value;
    if (field(line, "subType", 0, &value) || field(line, "deviceType", 0, &value))
        event.subtype = (int)value;
    return event;
}

static void list_add(uint64_t *list, int *count, uint64_t device_id)
{
    for (int index = 0; index < *count; index++)
        if (list[index] == device_id)
            return;
    /* A full list already means "do not inject", so dropping one more is safe. */
    if (*count < CTL_MAX)
        list[(*count)++] = device_id;
}

static void list_remove(uint64_t *list, int *count, uint64_t device_id)
{
    for (int index = 0; index < *count; index++)
    {
        if (list[index] == device_id)
        {
            list[index] = list[--*count];
            return;
        }
    }
}

void ctl_init(ctl_tracker *tracker)
{
    memset(tracker, 0, sizeof(*tracker));
}

ctl_presence ctl_others(const ctl_tracker *tracker)
{
    if (tracker->other_count > 0)
        return CTL_CONNECTED;
    return tracker->tables > 0 ? CTL_ALONE : CTL_UNKNOWN;
}

void ctl_quiet(ctl_tracker *tracker)
{
    if (!tracker->in_table)
        return;
    tracker->in_table = false;
    /* A header with no rows says nothing: keep what was known. */
    if (tracker->table_rows == 0)
        return;
    memcpy(tracker->others, tracker->table, sizeof(tracker->others));
    tracker->other_count = tracker->table_count;
    for (int index = 0; index < tracker->pending_count; index++)
        list_add(tracker->others, &tracker->other_count, tracker->pending[index]);
    tracker->tables++;
}

ctl_event ctl_feed(ctl_tracker *tracker, const char *line)
{
    const ctl_event event = ctl_parse(line);
    const bool named = event.device_id != 0 && event.device_id != EMPTY_SLOT;
    switch (event.type)
    {
    case CTL_NONE:
        break;
    case CTL_TABLE_HEADER:
        ctl_quiet(tracker);
        tracker->in_table = true;
        tracker->table_rows = 0;
        tracker->table_count = 0;
        break;
    case CTL_TABLE_ROW:
        tracker->table_rows++;
        if (named && event.device_id != tracker->own)
        {
            /* Counted at once; the end of the table only ever clears others. */
            list_add(tracker->table, &tracker->table_count, event.device_id);
            list_add(tracker->others, &tracker->other_count, event.device_id);
            /* From here on the table speaks for it. */
            list_remove(tracker->pending, &tracker->pending_count, event.device_id);
        }
        break;
    case CTL_ADDED:
        if (named && event.device_id != tracker->own)
        {
            list_add(tracker->others, &tracker->other_count, event.device_id);
            list_add(tracker->pending, &tracker->pending_count, event.device_id);
        }
        break;
    case CTL_REMOVED:
        if (named && event.device_id == tracker->own)
            tracker->own_removed = true;
        list_remove(tracker->others, &tracker->other_count, event.device_id);
        list_remove(tracker->table, &tracker->table_count, event.device_id);
        list_remove(tracker->pending, &tracker->pending_count, event.device_id);
        break;
    }
    return event;
}

void ctl_set_own(ctl_tracker *tracker, uint64_t device_id)
{
    tracker->own = device_id;
    tracker->own_removed = false;
    if (device_id != 0)
    {
        list_remove(tracker->others, &tracker->other_count, device_id);
        list_remove(tracker->table, &tracker->table_count, device_id);
        list_remove(tracker->pending, &tracker->pending_count, device_id);
    }
}

void ctl_forget_others(ctl_tracker *tracker)
{
    tracker->other_count = 0;
    tracker->pending_count = 0;
    tracker->in_table = false;
}
