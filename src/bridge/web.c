/*
 * ps5-cec2pad - the web panel's HTTP server.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "web.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "../common/log.h"

/* Made from panel.html by the Makefile. */
static const char page[] =
#include "panel_html.h"
    ;

/* Browsers open spare connections, so one would not do. */
#define CLIENTS 4
#define CLIENT_MS 4000
#define IDLE_POLL_MS 30
#define REOPEN_MS 5000

typedef struct client
{
    int file; /* negative: free */
    uint64_t since;
    size_t used;
    char request[2048];
    size_t head_length; /* 0: still reading */
    char head[256];
    char text[PANEL_TEXT];
    const char *body;
    size_t body_length;
    size_t sent;
} client;

static client g_clients[CLIENTS];
static int g_listener = -1;
static uint32_t g_port; /* 0: the panel is off */
static uint64_t g_next;
static uint64_t g_reopen;

static bool set_nonblocking(int file)
{
    const int flags = fcntl(file, F_GETFL, 0);
    return flags >= 0 && fcntl(file, F_SETFL, flags | O_NONBLOCK) == 0;
}

static bool listen_now(void)
{
    const int file = socket(AF_INET, SOCK_STREAM, 0);
    if (file < 0)
    {
        log_line("web: socket: %s", strerror(errno));
        return false;
    }
    const int on = 1;
    (void)setsockopt(file, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    struct sockaddr_in address;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons((uint16_t)g_port);
    if (bind(file, (struct sockaddr *)&address, sizeof(address)) != 0 ||
        listen(file, CLIENTS) != 0 || !set_nonblocking(file))
    {
        log_line("web: port %u: %s", g_port, strerror(errno));
        close(file);
        return false;
    }
    g_listener = file;
    log_line("web: panel on port %u", g_port);
    return true;
}

void web_open(uint32_t port)
{
    for (int index = 0; index < CLIENTS; index++)
        g_clients[index].file = -1;
    g_port = port;
    if (port != 0 && !listen_now())
        g_port = 0;
}

static void drop(client *self)
{
    close(self->file);
    self->file = -1;
}

void web_close(void)
{
    for (int index = 0; index < CLIENTS; index++)
        if (g_clients[index].file >= 0)
            drop(&g_clients[index]);
    if (g_listener >= 0)
        close(g_listener);
    g_listener = -1;
    g_port = 0;
}

const char *web_address(void)
{
    static char text[48];
    text[0] = '\0';
    if (g_port == 0)
        return text;
    /* Connecting a UDP socket sends nothing. It only picks the local address.
     * 192.0.2.1 is a documentation address (RFC 5737). */
    char local[INET_ADDRSTRLEN] = "PS5-IP-ADDRESS";
    const int file = socket(AF_INET, SOCK_DGRAM, 0);
    if (file >= 0)
    {
        struct sockaddr_in address;
        socklen_t length = sizeof(address);
        memset(&address, 0, sizeof(address));
        address.sin_family = AF_INET;
        address.sin_port = htons(9);
        address.sin_addr.s_addr = htonl(0xc0000201u);
        if (connect(file, (struct sockaddr *)&address, sizeof(address)) == 0 &&
            getsockname(file, (struct sockaddr *)&address, &length) == 0)
            (void)inet_ntop(AF_INET, &address.sin_addr, local, sizeof(local));
        close(file);
    }
    snprintf(text, sizeof(text), "http://%s:%u", local, g_port);
    return text;
}

static bool is_local(const struct sockaddr_in *peer)
{
    const uint32_t ip = ntohl(peer->sin_addr.s_addr);
    return (ip >> 24) == 10 || (ip >> 24) == 127 || (ip >> 20) == 0xac1 || (ip >> 16) == 0xc0a8 ||
           (ip >> 16) == 0xa9fe;
}

static void accept_clients(uint64_t now)
{
    for (int index = 0; index < CLIENTS; index++)
    {
        client *const slot = &g_clients[index];
        if (slot->file >= 0)
            continue;
        struct sockaddr_in peer;
        socklen_t length = sizeof(peer);
        const int file = accept(g_listener, (struct sockaddr *)&peer, &length);
        if (file < 0)
        {
            if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR && errno != ECONNABORTED)
            {
                /* The network may have gone away with rest mode. */
                log_line("web: accept: %s, trying again later", strerror(errno));
                close(g_listener);
                g_listener = -1;
                g_reopen = now + REOPEN_MS;
            }
            return;
        }
        if (!is_local(&peer) || !set_nonblocking(file))
        {
            close(file);
            continue;
        }
        slot->file = file;
        slot->since = now;
        slot->used = 0;
        slot->head_length = 0;
        slot->sent = 0;
    }
}

static const char *reason(int status)
{
    return status == 200 ? "OK" : status < 500 ? "Refused" : "Error";
}

static void answer(client *self, panel_reply reply)
{
    self->body = reply.body != NULL ? reply.body : page;
    self->body_length = reply.body != NULL ? reply.length : sizeof(page) - 1;
    const int length = snprintf(self->head, sizeof(self->head),
                                "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
                                "Cache-Control: no-store\r\nX-Frame-Options: DENY\r\n"
                                "Connection: close\r\n\r\n",
                                reply.status, reason(reply.status), reply.type, self->body_length);
    self->head_length = (size_t)length;
}

static bool retry_later(void)
{
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
}

static void serve(client *self, panel *handler, uint64_t now)
{
    if (now - self->since >= CLIENT_MS)
    {
        drop(self);
        return;
    }
    if (self->head_length == 0)
    {
        const ssize_t bytes = recv(self->file, self->request + self->used,
                                   sizeof(self->request) - 1 - self->used, 0);
        if (bytes <= 0)
        {
            if (bytes == 0 || !retry_later())
                drop(self);
            return;
        }
        self->used += (size_t)bytes;
        self->request[self->used] = '\0';
        if (strstr(self->request, "\r\n\r\n") != NULL)
            answer(self, panel_request(handler, self->request, now, self->text));
        else if (self->used + 1 >= sizeof(self->request))
            answer(self, (panel_reply){431, "text/plain", "too long", 8});
        else
            return;
    }
    while (self->sent < self->head_length + self->body_length)
    {
        const bool in_head = self->sent < self->head_length;
        const char *const from =
            in_head ? self->head + self->sent : self->body + (self->sent - self->head_length);
        const size_t left = (in_head ? self->head_length : self->head_length + self->body_length) -
                            self->sent;
        const ssize_t bytes = send(self->file, from, left, 0);
        if (bytes <= 0)
        {
            if (bytes == 0 || !retry_later())
                drop(self);
            return;
        }
        self->sent += (size_t)bytes;
    }
    (void)shutdown(self->file, SHUT_WR);
    drop(self);
}

void web_poll(panel *handler, uint64_t now)
{
    if (g_port == 0)
        return;
    if (g_listener < 0)
    {
        if (now < g_reopen)
            return;
        g_reopen = now + REOPEN_MS;
        if (!listen_now())
            return;
    }
    if (now >= g_next)
    {
        g_next = now + IDLE_POLL_MS;
        accept_clients(now);
    }
    for (int index = 0; index < CLIENTS; index++)
        if (g_clients[index].file >= 0)
            serve(&g_clients[index], handler, now);
}
