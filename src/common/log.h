/*
 * ps5-cec2pad - log file, klog and on-screen notifications.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef C2P_LOG_H
#define C2P_LOG_H

#include <stdint.h>

#define C2P_DIR "/data/cec2pad"

uint64_t now_us(void);
uint64_t now_ms(void);

/* Create /data/cec2pad and a new numbered log, e.g. probe-001.log. The path (or
 * "" when only klog is available) stays valid for the life of the process. */
const char *log_open(const char *name);
void log_close(void);

/* To the file and klog. One line, no newline needed. */
void log_line(const char *format, ...) __attribute__((format(printf, 1, 2)));
/* To the file only: for lines that came from klog, or too long for it. */
void log_file(const char *format, ...) __attribute__((format(printf, 1, 2)));

void notify(const char *format, ...) __attribute__((format(printf, 1, 2)));

#endif
