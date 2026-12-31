/*
 * ps5-cec2pad - pure remote-to-pad logic. No PS5 headers: this builds on the host.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef C2P_MAPPING_H
#define C2P_MAPPING_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/*
 * Pad button bits.
 * Sources: ps5-payload-dev/SDL src/joystick/ps5/SDL_ps5joystick.h
 * (PS5_PAD_BUTTON_*), and griches/PS5_DevLoop payload/main.c
 * (PS5LOOP_BUTTON_CREATE) and tools/ps5loop.py (BUTTONS), which inserted the
 * same values into a virtual pad on firmware 13.60.
 */
#define C2P_BTN_SHARE 0x00000001u
#define C2P_BTN_L3 0x00000002u
#define C2P_BTN_R3 0x00000004u
#define C2P_BTN_OPTIONS 0x00000008u
#define C2P_BTN_UP 0x00000010u
#define C2P_BTN_RIGHT 0x00000020u
#define C2P_BTN_DOWN 0x00000040u
#define C2P_BTN_LEFT 0x00000080u
#define C2P_BTN_L2 0x00000100u
#define C2P_BTN_R2 0x00000200u
#define C2P_BTN_L1 0x00000400u
#define C2P_BTN_R1 0x00000800u
#define C2P_BTN_TRIANGLE 0x00001000u
#define C2P_BTN_CIRCLE 0x00002000u
#define C2P_BTN_CROSS 0x00004000u
#define C2P_BTN_SQUARE 0x00008000u
/* PS button: DevLoop tools/ps5loop.py ("ps": 0x10000) and Ghostpad
 * virtualDS5research.md. UNVERIFIED via InsertData on 14.40. */
#define C2P_BTN_PS 0x00010000u
#define C2P_BTN_TOUCHPAD 0x00100000u

/*
 * Read-side flag: the system has taken this input. Never sent to the virtual pad.
 * Sources: cobanov/PS5LM ps5/app/usb_input.hpp (pad_bits::kIntercepted),
 * MoHadiShibli/Control4Free launcher/input.h, 02dnot/Jelly5 app/src/nuvio_input.c.
 */
#define C2P_BTN_INTERCEPTED 0x80000000u

/*
 * Sony remote key codes, the byte at 0x6c of a pad sample. These are not HDMI-CEC
 * wire opcodes. Source: PS5-SDL SDL_ps5remote.c (remote_key_map). 13 and 15 were
 * also captured on hardware by Jelly5 (app/src/nuvio_input.c).
 */
#define C2P_CODE_OK 13
#define C2P_CODE_BACK 15
#define C2P_CODE_MENU 18
#define C2P_CODE_PLAY 22
#define C2P_CODE_PAUSE 26
#define C2P_CODE_PLAY_PAUSE 45

#define C2P_CODES 256
/* The arrows arrive as button bits, not codes. They get key numbers after the codes. */
#define C2P_KEY_UP 256
#define C2P_KEY_RIGHT 257
#define C2P_KEY_DOWN 258
#define C2P_KEY_LEFT 259
/* Any other bit a remote may set, known or not: this plus the bit's index. No source
 * lists such a remote (UNVERIFIED), but its keys can still be learned. Bit 31 is the
 * intercepted flag and never a key. */
#define C2P_KEY_BIT 260
#define C2P_KEYS (C2P_KEY_BIT + 31)

typedef struct c2p_config
{
    uint32_t code_to_button[C2P_KEYS]; /* by key number; 0: not mapped */
    uint32_t release_ms;                /* a button must be absent this long to be released */
    uint32_t first_repeat_ms;           /* arrows: a held key's second pulse starts then; 0: off */
    uint32_t repeat_ms;                 /* the same, for everything but the arrows */
    uint32_t long_ok;                   /* button tapped by a long press of OK; 0: none */
    uint32_t long_ok_ms;                /* how long OK must be held for that */
    uint32_t min_hold_ms;               /* a shorter tap is stretched to this */
    uint32_t max_hold_ms;               /* a longer hold is let go; 0: no limit */
    bool forward_intercepted;           /* forward input the system has taken */
    bool dismiss_prompt;                /* bridge: Circle to close "Who's using this controller?" */
    bool trust_pad_check;               /* bridge: go on without klog's controller table */
    bool quiet_in_menus;                /* bridge: leave the console's own screens to the console */
    bool custom_mode;                   /* bridge: the panel's own mapping is in use */
    bool web;                           /* bridge: serve the web panel */
    uint32_t web_port;
} c2p_config;

typedef struct c2p_remote_sample
{
    bool valid;       /* the read succeeded and the remote port is connected */
    uint32_t buttons; /* raw button word, flags included */
    uint8_t code;     /* raw byte 0x6c */
    bool system_front; /* the home screen or PS menu is in front and reads the remote itself */
} c2p_remote_sample;

typedef struct c2p_state
{
    bool armed;       /* a neutral sample was seen since the last reset */
    uint32_t out;     /* what the pad holds now */
    uint32_t seen;    /* decoded buttons in the previous sample */
    uint32_t skipped; /* a second pulse that may be a key held a little long */
    uint64_t skipped_at[32];
    uint32_t expired; /* let go by max_hold_ms, waiting for the real release */
    bool ok_active;   /* OK went down and is not finished (long_ok only) */
    bool ok_fired;    /* the long press was already sent */
    bool ok_quiet;    /* the console has seen this OK: do not press it again */
    bool quiet;       /* the console has the remote, or a key it saw is still down */
    uint64_t quiet_at;
    uint64_t ok_start;
    uint64_t ok_last;
    uint32_t tap;     /* a button being tapped on OK's behalf */
    uint64_t tap_until;
    uint64_t pressed_at[32];
    uint64_t last_seen[32];
} c2p_state;

void c2p_config_defaults(c2p_config *config);

/* Apply one "key=value" line. Returns 0 when it was applied, blank or a comment,
 * and -1 when it was not understood (nothing changes). */
int c2p_config_line(c2p_config *config, const char *line);

/* Write the mapping as lines c2p_config_line reads back. False on a write error. */
bool c2p_config_write_map(const c2p_config *config, FILE *file);

/* The key held in a sample, 0 for none. Input that would not be forwarded is none. */
int c2p_sample_key(const c2p_config *config, const c2p_remote_sample *sample);

/* The pad buttons one raw sample stands for, with no timing applied. */
uint32_t c2p_decode(const c2p_config *config, uint32_t buttons, uint8_t code);

/* Let go of everything. Nothing is pressed again until the remote is neutral. */
void c2p_reset(c2p_state *state);

/* Feed one sample; returns the buttons to hold on the pad. now_ms must not go back. */
uint32_t c2p_update(c2p_state *state, const c2p_config *config, const c2p_remote_sample *sample,
                    uint64_t now_ms);

/* For logs. */
const char *c2p_code_name(uint8_t code);
const char *c2p_key_text(int key, char *text, size_t size);
/* "cross" and so on. By name: false when unknown. By index: NULL past the last. */
bool c2p_button_from_name(const char *name, uint32_t *bit);
const char *c2p_button_at(size_t index, uint32_t *bit);
const char *c2p_buttons_text(uint32_t buttons, char *text, size_t size);

#endif
