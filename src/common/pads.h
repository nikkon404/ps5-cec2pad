/*
 * ps5-cec2pad - reading the CEC remote, and asking whether a controller is connected.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef C2P_PADS_H
#define C2P_PADS_H

#include <stdbool.h>
#include <stdint.h>

#include "../mapping.h"
#include "pad_api.h"

typedef struct pad_port
{
    int user_id;
    int type;
    int handle; /* negative: not open */
    bool owned; /* opened here, so closed here */
    int last_open;
    int last_read;
    bool logged;
    uint64_t retry_at;
} pad_port;

/* What a read fills: 120 bytes, and room to notice a longer sample. */
typedef struct pad_raw
{
    pad_data_t data;
    uint8_t tail[136];
} pad_raw;
#define PAD_TAIL_FILL 0xa5

void pad_port_init(pad_port *port, int user_id, int type);
/* Open if needed (at most once a second) and read. Changes in the return codes
 * are logged. False when there is no sample. */
bool pad_port_read(pad_port *port, pad_raw *raw);
void pad_port_close(pad_port *port);

void remote_init(pad_port *port);
/* Turn a read of the remote port into the mapping's input. */
c2p_remote_sample remote_sample(bool read, const pad_raw *raw);

typedef enum pad_presence
{
    PRESENCE_UNKNOWN, /* some call failed: nothing can be concluded */
    PRESENCE_NONE,
    PRESENCE_CONNECTED
} pad_presence;

/* The first standard pad of each signed-in user. Ask only while the virtual pad
 * does not exist: it would be counted too. */
typedef struct user_pads
{
    pad_port ports[4];
    bool ready;
    int last_list;
    pad_presence last;
} user_pads;

void user_pads_init(user_pads *pads);
pad_presence user_pads_check(user_pads *pads);
void user_pads_close(user_pads *pads);
const char *presence_name(pad_presence presence);

#endif
