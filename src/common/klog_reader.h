/*
 * ps5-cec2pad - reading the kernel log for controller events.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef C2P_KLOG_READER_H
#define C2P_KLOG_READER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "controllers.h"

typedef struct klog_reader
{
    int file; /* negative: closed */
    char line[1024];
    size_t used;
    uint64_t last_data_ms;
    uint64_t last_table_ms;
} klog_reader;

/* Connects out to the console's own klog server (127.0.0.1:3232), or opens
 * /dev/klog. It never listens. */
bool klog_reader_open(klog_reader *reader);
void klog_reader_close(klog_reader *reader);

/* Read what is there without waiting, feeding the tracker and copying controller
 * lines to the log file. False when the log ended or failed. on_event may be NULL. */
typedef void (*klog_event_fn)(const ctl_event *event, void *context);
bool klog_reader_poll(klog_reader *reader, ctl_tracker *tracker, klog_event_fn on_event,
                      void *context);

/* A new reader is sent the log's past: read until it has been quiet for 300 ms, or
 * for 5 s at most. */
bool klog_reader_drain(klog_reader *reader, ctl_tracker *tracker);

#endif
