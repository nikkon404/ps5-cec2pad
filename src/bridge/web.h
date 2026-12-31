/*
 * ps5-cec2pad - the web panel's HTTP server.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * No threads and no allocation: the bridge calls web_poll from its own loop, and
 * nothing here waits. Only clients with a local network address are answered.
 */
#ifndef C2P_WEB_H
#define C2P_WEB_H

#include <stdint.h>

#include "../panel.h"

void web_open(uint32_t port);
void web_poll(panel *handler, uint64_t now);
void web_close(void);
/* "http://<address>:<port>" for the user, or "" when the panel is off. */
const char *web_address(void);

#endif
