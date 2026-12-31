/*
 * ps5-cec2pad - log file, klog and on-screen notifications.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "log.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <ps5/klog.h>

#include "controllers.h"

/* Stop writing the file here, so a noisy field cannot fill the disk. */
#define LOG_MAX_BYTES (16l * 1024 * 1024)

static FILE *g_file;
static char g_path[64];
static long g_bytes;
static uint64_t g_start;

uint64_t now_us(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000000u + (uint64_t)now.tv_nsec / 1000u;
}

uint64_t now_ms(void)
{
    return now_us() / 1000u;
}

const char *log_open(const char *name)
{
    g_start = now_ms();
    g_path[0] = '\0';
    /* 0777 and 0666, so that an FTP server can read and remove what is here. */
    if (mkdir(C2P_DIR, 0777) != 0 && errno != EEXIST)
        klog_printf(CTL_OWN_TAG "mkdir %s: %s\n", C2P_DIR, strerror(errno));
    (void)chmod(C2P_DIR, 0777);
    for (int number = 1; number <= 999; number++)
    {
        snprintf(g_path, sizeof(g_path), "%s/%s-%03d.log", C2P_DIR, name, number);
        const int file = open(g_path, O_WRONLY | O_CREAT | O_EXCL, 0666);
        if (file >= 0)
        {
            (void)fchmod(file, 0666);
            g_file = fdopen(file, "w");
            if (g_file == NULL)
                close(file);
            break;
        }
        if (errno != EEXIST)
        {
            klog_printf(CTL_OWN_TAG "open %s: %s\n", g_path, strerror(errno));
            break;
        }
    }
    if (g_file == NULL)
        g_path[0] = '\0';
    return g_path;
}

void log_close(void)
{
    if (g_file != NULL)
        fclose(g_file);
    g_file = NULL;
}

static void write_file(const char *text)
{
    if (g_file == NULL || g_bytes > LOG_MAX_BYTES)
        return;
    const uint64_t at = now_ms() - g_start;
    const int bytes = fprintf(g_file, "[%4llu.%03llu] %s\n", (unsigned long long)(at / 1000),
                              (unsigned long long)(at % 1000), text);
    if (bytes > 0)
        g_bytes += bytes;
    if (g_bytes > LOG_MAX_BYTES)
        fprintf(g_file, "log limit reached, nothing more is written here\n");
    /* Flushed line by line: after a panic, what is on disk is all there is. */
    fflush(g_file);
}

void log_line(const char *format, ...)
{
    char text[480]; /* klog_printf (SDK crt/klog.c) formats into 0x200 bytes */
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(text, sizeof(text), format, arguments);
    va_end(arguments);
    write_file(text);
    klog_printf(CTL_OWN_TAG "%s\n", text);
}

void log_file(const char *format, ...)
{
    char text[1200];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(text, sizeof(text), format, arguments);
    va_end(arguments);
    write_file(text);
}

/* The request's layout and the call: ps5-payload-dev/elfldr notify.c,
 * Copyright (C) 2024 John Törnblom, GPL-3.0-or-later. */
typedef struct notify_request
{
    char useless1[45];
    char message[3075];
} notify_request_t;

int sceKernelSendNotificationRequest(int, notify_request_t *, size_t, int);

void notify(const char *format, ...)
{
    static notify_request_t request;
    memset(&request, 0, sizeof(request));
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(request.message, sizeof(request.message), format, arguments);
    va_end(arguments);
    (void)sceKernelSendNotificationRequest(0, &request, sizeof(request), 0);
}
