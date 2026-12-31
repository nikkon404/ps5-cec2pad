/*
 * ps5-cec2pad - what the web panel does, without sockets or PS5 headers, so the
 * host tests cover it.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef C2P_PANEL_H
#define C2P_PANEL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "mapping.h"

#define PANEL_LISTEN_MS 10000
/* Fits every button with a few keys each; a longer answer is refused, not cut. */
#define PANEL_TEXT 3072

typedef struct panel
{
    const c2p_config *base; /* default mode */
    c2p_config *custom;     /* custom mode; its custom_mode says which is in use */
    const char *status;     /* "starting", "waiting" or "ready" */

    uint32_t listen; /* the pad button waiting for a key, 0: not listening */
    uint64_t listen_until;
    bool listen_armed; /* no key was down since listening began */
    uint64_t quiet_until; /* the key just learned is not forwarded */
    int last_key;
    char message[128];

    /* For the bridge to act on and clear. */
    bool changed; /* another mapping is in use: let go of everything */
    bool save;
    bool stop;
} panel;

typedef struct panel_reply
{
    int status;
    const char *type;
    const char *body; /* NULL: the page itself */
    size_t length;
} panel_reply;

void panel_init(panel *self, const c2p_config *base, c2p_config *custom);
const c2p_config *panel_config(const panel *self);

/* Feed the key held now, 0 for none, also when only time has passed. True: the
 * panel is using the remote, so nothing may be forwarded. */
bool panel_input(panel *self, int key, uint64_t now_ms);
void panel_save_failed(panel *self);

/* Answer one HTTP request (NUL-terminated headers). text holds PANEL_TEXT bytes and
 * must outlive the reply. */
panel_reply panel_request(panel *self, const char *request, uint64_t now_ms, char *text);

#endif
