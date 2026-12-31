/*
 * ps5-cec2pad - what the web panel does.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "panel.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "version.h"

/* Longer than the first gap of a held key (about 200 ms on 14.40, mapping.c). */
#define QUIET_MS 300

void panel_init(panel *self, const c2p_config *base, c2p_config *custom)
{
    memset(self, 0, sizeof(*self));
    self->base = base;
    self->custom = custom;
    self->status = "starting";
}

const c2p_config *panel_config(const panel *self)
{
    return self->custom->custom_mode ? self->custom : self->base;
}

static void say(panel *self, const char *format, ...) __attribute__((format(printf, 2, 3)));
static void say(panel *self, const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(self->message, sizeof(self->message), format, arguments);
    va_end(arguments);
}

static void unmap(panel *self, uint32_t button)
{
    for (int key = 0; key < C2P_KEYS; key++)
        if (self->custom->code_to_button[key] == button)
            self->custom->code_to_button[key] = 0;
}

static void changed(panel *self)
{
    self->changed = true;
    self->save = true;
}

bool panel_input(panel *self, int key, uint64_t now_ms)
{
    if (key != 0)
        self->last_key = key;
    if (self->listen != 0)
    {
        if (now_ms >= self->listen_until)
        {
            self->listen = 0;
            say(self, "No input was given. Nothing was changed.");
        }
        else if (key == 0)
            self->listen_armed = true;
        else if (self->listen_armed)
        {
            /* One key per button and one button per key. */
            char name[32];
            char button[32];
            char before[32];
            const uint32_t old = self->custom->code_to_button[key];
            unmap(self, self->listen);
            self->custom->code_to_button[key] = self->listen;
            c2p_key_text(key, name, sizeof(name));
            c2p_buttons_text(self->listen, button, sizeof(button));
            if (old != 0 && old != self->listen)
                say(self, "Saved: %s is now %s (it was %s).", name, button,
                    c2p_buttons_text(old, before, sizeof(before)));
            else
                say(self, "Saved: %s is now %s.", name, button);
            self->listen = 0;
            self->quiet_until = now_ms + QUIET_MS;
            changed(self);
        }
        return true;
    }
    if (now_ms >= self->quiet_until)
        return false;
    if (key != 0)
        self->quiet_until = now_ms + QUIET_MS;
    return true;
}

void panel_save_failed(panel *self)
{
    say(self, "In use now, but it could not be saved for next time.");
}

typedef struct writer
{
    char *text;
    size_t used;
    bool full;
} writer;

static void put(writer *out, const char *format, ...) __attribute__((format(printf, 2, 3)));
static void put(writer *out, const char *format, ...)
{
    if (out->full)
        return;
    va_list arguments;
    va_start(arguments, format);
    const int step =
        vsnprintf(out->text + out->used, PANEL_TEXT - out->used, format, arguments);
    va_end(arguments);
    if (step < 0 || (size_t)step >= PANEL_TEXT - out->used)
        out->full = true;
    else
        out->used += (size_t)step;
}

static panel_reply plain(int status, const char *text)
{
    return (panel_reply){status, "text/plain", text, strlen(text)};
}

/* Every string put here is one of this program's own, with nothing to escape. */
static panel_reply state_reply(const panel *self, uint64_t now_ms, char *text)
{
    const c2p_config *const config = panel_config(self);
    writer out = {text, 0, false};
    char name[32];
    put(&out, "{\"version\":\"" C2P_VERSION "\",\"mode\":\"%s\",\"status\":\"%s\",\"listen\":\"%s\",\"left\":%u,",
        self->custom->custom_mode ? "custom" : "default", self->status,
        self->listen != 0 ? c2p_buttons_text(self->listen, name, sizeof(name)) : "",
        self->listen != 0 && self->listen_until > now_ms
            ? (unsigned)(self->listen_until - now_ms)
            : 0u);
    put(&out, "\"message\":\"%s\",\"last\":\"%s\",\"long_ok\":\"", self->message,
        self->last_key != 0 ? c2p_key_text(self->last_key, name, sizeof(name)) : "");
    put(&out, "%s\",\"map\":{",
        config->long_ok != 0 ? c2p_buttons_text(config->long_ok, name, sizeof(name)) : "");
    uint32_t bit = 0;
    const char *button = NULL;
    for (size_t index = 0; (button = c2p_button_at(index, &bit)) != NULL; index++)
    {
        put(&out, "%s\"%s\":\"", index > 0 ? "," : "", button);
        bool first = true;
        for (int key = 1; key < C2P_KEYS; key++)
        {
            if (config->code_to_button[key] != bit)
                continue;
            /* A pad button that stands for itself: few remotes have it, so showing it
             * would look like a key of this one. */
            if (key >= C2P_KEY_BIT && bit == UINT32_C(1) << (key - C2P_KEY_BIT))
                continue;
            put(&out, "%s%s", first ? "" : ", ", c2p_key_text(key, name, sizeof(name)));
            first = false;
        }
        put(&out, "\"");
    }
    put(&out, "}}");
    if (out.full)
        return plain(500, "too many mappings to show");
    return (panel_reply){200, "application/json", text, out.used};
}

/* The value of a header, or NULL. */
static const char *header(const char *request, const char *name)
{
    const size_t length = strlen(name);
    for (const char *line = strstr(request, "\r\n"); line != NULL; line = strstr(line, "\r\n"))
    {
        line += 2;
        if (strncasecmp(line, name, length) == 0 && line[length] == ':')
        {
            line += length + 1;
            return line + strspn(line, " \t");
        }
    }
    return NULL;
}

panel_reply panel_request(panel *self, const char *request, uint64_t now_ms, char *text)
{
    char method[8];
    char path[32];
    char value[16] = "";
    if (sscanf(request, "%7[A-Z] %31[a-z/]?v=%15[a-z0-9]", method, path, value) < 2)
        return plain(400, "bad request");

    /* Other web sites must not reach this through the visitor's browser. A name that
     * was made to point here is not an address, and a page elsewhere cannot send the
     * extra header without asking first, which is never granted. */
    const char *const host = header(request, "Host");
    if (host == NULL || host[strspn(host, "0123456789.:")] != '\r')
        return plain(403, "open this page by the console's IP address");

    if (strcmp(method, "GET") == 0)
    {
        if (strcmp(path, "/") == 0)
            return (panel_reply){200, "text/html; charset=utf-8", NULL, 0};
        if (strcmp(path, "/api/state") == 0)
            return state_reply(self, now_ms, text);
        return plain(404, "not found");
    }
    if (strcmp(method, "POST") != 0)
        return plain(405, "not allowed");
    if (header(request, "X-Cec2pad") == NULL)
        return plain(403, "not from the panel");

    c2p_config *const custom = self->custom;
    uint32_t button = 0;
    if (strcmp(path, "/api/stop") == 0)
    {
        self->stop = true;
        say(self, "Stopping.");
    }
    else if (strcmp(path, "/api/cancel") == 0)
    {
        if (self->listen != 0)
            say(self, "Cancelled. Nothing was changed.");
        self->listen = 0;
    }
    else if (strcmp(path, "/api/mode") == 0)
    {
        if (strcmp(value, "custom") != 0 && strcmp(value, "default") != 0)
            return plain(400, "unknown mode");
        custom->custom_mode = value[0] == 'c';
        self->listen = 0;
        say(self, "%s mode is on.", custom->custom_mode ? "Advanced" : "Simple");
        changed(self);
    }
    else if (!custom->custom_mode)
        return plain(409, "switch to Advanced first");
    else if (strcmp(path, "/api/listen") == 0)
    {
        if (!c2p_button_from_name(value, &button))
            return plain(400, "unknown button");
        self->listen = button;
        self->listen_until = now_ms + PANEL_LISTEN_MS;
        self->listen_armed = false;
        self->message[0] = '\0';
    }
    else if (strcmp(path, "/api/clear") == 0)
    {
        if (!c2p_button_from_name(value, &button))
            return plain(400, "unknown button");
        unmap(self, button);
        say(self, "Removed: nothing presses %s now.", value);
        changed(self);
    }
    else if (strcmp(path, "/api/long") == 0)
    {
        custom->long_ok = strcmp(value, "1") == 0 ? C2P_BTN_PS : 0;
        say(self, custom->long_ok != 0 ? "Holding OK is the PS button." : "Holding OK does nothing special.");
        changed(self);
    }
    else if (strcmp(path, "/api/reset") == 0)
    {
        *custom = *self->base;
        custom->custom_mode = true;
        self->listen = 0;
        say(self, "Your buttons are back to the defaults.");
        changed(self);
    }
    else
        return plain(404, "not found");
    return state_reply(self, now_ms, text);
}
