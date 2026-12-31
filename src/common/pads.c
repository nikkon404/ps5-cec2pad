/*
 * ps5-cec2pad - reading the CEC remote, and asking whether a controller is connected.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The open, already-opened and read sequence follows PS5-SDL
 * src/video/ps5/SDL_ps5remote.c (PS5_Remote_Init, PS5_Remote_PumpEvents).
 */
#include "pads.h"

#include <string.h>

#include "log.h"

#define RETRY_MS 1000

void pad_port_init(pad_port *port, int user_id, int type)
{
    memset(port, 0, sizeof(*port));
    port->user_id = user_id;
    port->type = type;
    port->handle = -1;
}

static void port_open(pad_port *port)
{
    const uint64_t now = now_ms();
    if (now < port->retry_at)
        return;
    port->retry_at = now + RETRY_MS;

    int handle = scePadOpen(port->user_id, port->type, 0, NULL);
    const int opened = handle;
    bool owned = handle > 0;
    if ((uint32_t)handle == PAD_ERROR_ALREADY_OPENED)
    {
        handle = scePadGetHandle(port->user_id, port->type, 0);
        owned = false;
    }
    if (!port->logged || opened != port->last_open || handle > 0)
        log_line("scePadOpen(0x%x, %d, 0) = 0x%08x, handle = 0x%08x%s", (uint32_t)port->user_id,
                 port->type, (uint32_t)opened, (uint32_t)handle, owned ? "" : " (not ours)");
    port->logged = true;
    port->last_open = opened;
    if (handle > 0)
    {
        port->handle = handle;
        port->owned = owned;
        port->last_read = 0;
    }
}

bool pad_port_read(pad_port *port, pad_raw *raw)
{
    if (port->handle < 0)
        port_open(port);
    if (port->handle < 0)
        return false;
    memset(&raw->data, 0, sizeof(raw->data));
    memset(raw->tail, PAD_TAIL_FILL, sizeof(raw->tail));
    const int result = scePadReadState(port->handle, raw);
    if (result != port->last_read)
        log_line("scePadReadState(user 0x%x, port %d) = 0x%08x", (uint32_t)port->user_id,
                 port->type, (uint32_t)result);
    port->last_read = result;
    if (result != 0)
    {
        pad_port_close(port);
        port->retry_at = now_ms() + RETRY_MS;
        return false;
    }
    return true;
}

void pad_port_close(pad_port *port)
{
    if (port->handle >= 0 && port->owned)
        log_line("scePadClose(0x%08x) = 0x%08x", (uint32_t)port->handle,
                 (uint32_t)scePadClose(port->handle));
    port->handle = -1;
    port->owned = false;
}

void remote_init(pad_port *port)
{
    pad_port_init(port, PAD_USER_SYSTEM, PAD_PORT_REMOTE);
}

c2p_remote_sample remote_sample(bool read, const pad_raw *raw)
{
    c2p_remote_sample sample = {.valid = false};
    if (!read || raw->data.connected == 0)
        return sample;
    sample.valid = true;
    sample.buttons = raw->data.buttons;
    sample.code = ((const uint8_t *)&raw->data)[PAD_REMOTE_CODE_OFFSET];
    return sample;
}

void user_pads_init(user_pads *pads)
{
    memset(pads, 0, sizeof(*pads));
    for (int index = 0; index < 4; index++)
        pad_port_init(&pads->ports[index], -1, PAD_PORT_STANDARD);
}

pad_presence user_pads_check(user_pads *pads)
{
    /* PS5-SDL SDL_ps5joystick.c (PS5_JoystickDetect): four ids, -1 for none. */
    int users[4] = {-1, -1, -1, -1};
    const int listed = sceUserServiceGetLoginUserIdList(users);
    if (!pads->ready || listed != pads->last_list)
        log_line("sceUserServiceGetLoginUserIdList = 0x%08x [0x%x 0x%x 0x%x 0x%x]",
                 (uint32_t)listed, (uint32_t)users[0], (uint32_t)users[1], (uint32_t)users[2],
                 (uint32_t)users[3]);

    int answered = 0;
    int failed = 0;
    int connected = 0;
    for (int index = 0; listed == 0 && index < 4; index++)
    {
        pad_port *const port = &pads->ports[index];
        if (port->user_id != users[index])
        {
            pad_port_close(port);
            pad_port_init(port, users[index], PAD_PORT_STANDARD);
        }
        if (users[index] == -1)
            continue;
        pad_raw raw;
        if (!pad_port_read(port, &raw))
            failed++;
        else
        {
            answered++;
            if (raw.data.connected != 0)
                connected++;
        }
    }

    pad_presence presence = PRESENCE_UNKNOWN;
    if (connected > 0)
        presence = PRESENCE_CONNECTED;
    else if (answered > 0 && failed == 0)
        presence = PRESENCE_NONE;
    if (!pads->ready || presence != pads->last)
        log_line("controllers: pad service says %s (users answered=%d failed=%d connected=%d)",
                 presence_name(presence), answered, failed, connected);
    pads->ready = true;
    pads->last_list = listed;
    pads->last = presence;
    return presence;
}

void user_pads_close(user_pads *pads)
{
    for (int index = 0; index < 4; index++)
        pad_port_close(&pads->ports[index]);
}

const char *presence_name(pad_presence presence)
{
    switch (presence)
    {
    case PRESENCE_NONE:
        return "none connected";
    case PRESENCE_CONNECTED:
        return "CONNECTED";
    case PRESENCE_UNKNOWN:
        break;
    }
    return "UNKNOWN";
}
