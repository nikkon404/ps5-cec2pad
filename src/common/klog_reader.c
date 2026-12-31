/*
 * ps5-cec2pad - reading the kernel log for controller events.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Follows klog_open and klog_read in griches/PS5_DevLoop payload/main.c,
 * Copyright (C) 2026 Gary Riches, GPL-3.0-or-later.
 */
#include "klog_reader.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "log.h"

#define KLOG_PORT 3232
#define QUIET_MS 300

bool klog_reader_open(klog_reader *reader)
{
    memset(reader, 0, sizeof(*reader));
    reader->file = -1;
    reader->last_data_ms = now_ms();

    const int connection = socket(AF_INET, SOCK_STREAM, 0);
    if (connection >= 0)
    {
        struct sockaddr_in address;
        memset(&address, 0, sizeof(address));
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address.sin_port = htons(KLOG_PORT);
        if (connect(connection, (struct sockaddr *)&address, sizeof(address)) == 0)
        {
            log_line("klog: reading the klog server on 127.0.0.1:%d", KLOG_PORT);
            reader->file = connection;
            return true;
        }
        log_line("klog: no server on 127.0.0.1:%d: %s", KLOG_PORT, strerror(errno));
        close(connection);
    }
    reader->file = open("/dev/klog", O_RDONLY | O_NONBLOCK);
    if (reader->file < 0)
        log_line("klog: open /dev/klog: %s", strerror(errno));
    else
        log_line("klog: reading /dev/klog");
    return reader->file >= 0;
}

void klog_reader_close(klog_reader *reader)
{
    if (reader->file >= 0)
        close(reader->file);
    reader->file = -1;
}

static void take_line(klog_reader *reader, ctl_tracker *tracker, klog_event_fn on_event,
                      void *context)
{
    reader->line[reader->used] = '\0';
    reader->used = 0;
    /* Log anything that mentions these, parsed or not: the format on 14.40 is
     * UNVERIFIED, and this is how it gets known. */
    if (strstr(reader->line, CTL_OWN_TAG) == NULL &&
        (strstr(reader->line, "[CIM]") != NULL || strstr(reader->line, "DEVICE_ADDED") != NULL ||
         strstr(reader->line, "DEVICE_REMOVED") != NULL ||
         strstr(reader->line, "DEVICE_OWNER_CHANGED") != NULL))
        log_file("klog| %s", reader->line);
    const ctl_event event = ctl_feed(tracker, reader->line);
    if (event.type == CTL_TABLE_HEADER || event.type == CTL_TABLE_ROW)
        reader->last_table_ms = now_ms();
    if (event.type != CTL_NONE && on_event != NULL)
        on_event(&event, context);
}

bool klog_reader_poll(klog_reader *reader, ctl_tracker *tracker, klog_event_fn on_event,
                      void *context)
{
    if (reader->file < 0)
        return false;
    /* Bounded, so that a flood cannot hold up the pad. */
    for (int round = 0; round < 16; round++)
    {
        struct pollfd wait = {.fd = reader->file, .events = POLLIN};
        if (poll(&wait, 1, 0) <= 0)
            break;
        char chunk[1024];
        const ssize_t bytes = read(reader->file, chunk, sizeof(chunk));
        if (bytes < 0 && (errno == EAGAIN || errno == EINTR))
            break;
        if (bytes <= 0)
        {
            log_line("klog: ended: %s", bytes == 0 ? "closed" : strerror(errno));
            klog_reader_close(reader);
            return false;
        }
        reader->last_data_ms = now_ms();
        for (ssize_t index = 0; index < bytes; index++)
        {
            if (chunk[index] != '\n' && reader->used + 1 < sizeof(reader->line))
                reader->line[reader->used++] = chunk[index];
            else
                take_line(reader, tracker, on_event, context);
        }
    }
    /* Other processes log too: a table ends when no more of its rows come. */
    if (now_ms() - reader->last_table_ms >= QUIET_MS)
        ctl_quiet(tracker);
    return true;
}

bool klog_reader_drain(klog_reader *reader, ctl_tracker *tracker)
{
    const uint64_t deadline = now_ms() + 5000;
    reader->last_data_ms = now_ms();
    while (now_ms() < deadline)
    {
        if (!klog_reader_poll(reader, tracker, NULL, NULL))
            return false;
        if (now_ms() - reader->last_data_ms >= QUIET_MS)
            break;
        usleep(5000);
    }
    ctl_quiet(tracker);
    log_line("klog: past read, tables=%u other devices=%d", tracker->tables,
             tracker->other_count);
    return true;
}
