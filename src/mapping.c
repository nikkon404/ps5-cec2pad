/*
 * ps5-cec2pad - pure remote-to-pad logic. No PS5 headers: this builds on the host.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "mapping.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const struct
{
    const char *name;
    uint32_t bit;
} button_names[] = {
    {"up", C2P_BTN_UP},           {"down", C2P_BTN_DOWN},         {"left", C2P_BTN_LEFT},
    {"right", C2P_BTN_RIGHT},     {"cross", C2P_BTN_CROSS},       {"circle", C2P_BTN_CIRCLE},
    {"square", C2P_BTN_SQUARE},   {"triangle", C2P_BTN_TRIANGLE}, {"share", C2P_BTN_SHARE},
    {"options", C2P_BTN_OPTIONS}, {"l1", C2P_BTN_L1},             {"r1", C2P_BTN_R1},
    {"l2", C2P_BTN_L2},           {"r2", C2P_BTN_R2},             {"l3", C2P_BTN_L3},
    {"r3", C2P_BTN_R3},           {"ps", C2P_BTN_PS},             {"touchpad", C2P_BTN_TOUCHPAD},
};
#define BUTTON_NAMES (sizeof(button_names) / sizeof(button_names[0]))

/* The bits a remote is known to send, and the key each stands for: PS5-SDL
 * src/video/ps5/SDL_ps5remote.c (remote_btn_map). */
static const struct
{
    uint32_t bit;
    int key;
    const char *arrow;
} remote_bits[] = {
    {C2P_BTN_UP, C2P_KEY_UP, "up"},           {C2P_BTN_RIGHT, C2P_KEY_RIGHT, "right"},
    {C2P_BTN_DOWN, C2P_KEY_DOWN, "down"},     {C2P_BTN_LEFT, C2P_KEY_LEFT, "left"},
    {C2P_BTN_CROSS, C2P_CODE_OK, NULL},       {C2P_BTN_CIRCLE, C2P_CODE_BACK, NULL},
    {C2P_BTN_OPTIONS, C2P_CODE_MENU, NULL},
};
#define REMOTE_BITS (sizeof(remote_bits) / sizeof(remote_bits[0]))

/* Every bit that is a pad button's. */
static uint32_t pad_bits(void)
{
    uint32_t bits = 0;
    for (size_t index = 0; index < BUTTON_NAMES; index++)
        bits |= button_names[index].bit;
    return bits;
}

static int bit_key(unsigned index)
{
    for (size_t entry = 0; entry < REMOTE_BITS; entry++)
        if (remote_bits[entry].bit == UINT32_C(1) << index)
            return remote_bits[entry].key;
    return C2P_KEY_BIT + (int)index;
}

void c2p_config_defaults(c2p_config *config)
{
    memset(config, 0, sizeof(*config));
    config->code_to_button[C2P_CODE_OK] = C2P_BTN_CROSS;
    config->code_to_button[C2P_CODE_BACK] = C2P_BTN_CIRCLE;
    config->code_to_button[C2P_CODE_MENU] = C2P_BTN_OPTIONS;
    config->code_to_button[C2P_KEY_UP] = C2P_BTN_UP;
    config->code_to_button[C2P_KEY_RIGHT] = C2P_BTN_RIGHT;
    config->code_to_button[C2P_KEY_DOWN] = C2P_BTN_DOWN;
    config->code_to_button[C2P_KEY_LEFT] = C2P_BTN_LEFT;
    /* A remote that sends another pad button means that button. Not PS: the console
     * acts on that one everywhere. */
    for (size_t index = 0; index < BUTTON_NAMES; index++)
        for (unsigned bit = 0; bit < 31; bit++)
            if (button_names[index].bit == UINT32_C(1) << bit && bit_key(bit) >= C2P_KEY_BIT &&
                button_names[index].bit != C2P_BTN_PS)
                config->code_to_button[bit_key(bit)] = button_names[index].bit;
    /* Play, pause and play/pause stay unmapped until a probe log shows which
     * code this TV sends. See docs/TESTING.md. */
    /* Measured on firmware 14.40 with one TV: a press is a pulse of 66-71 ms. A
     * held key repeats it, after a first gap of about 200 ms and then gaps of about
     * 95 ms. Quick separate arrow taps left gaps of 152 ms and more, so the first
     * gap cannot be told from a tap. Arrows favour quick taps (a hold moves once,
     * then holds); other keys favour never pressing twice.
     * The second pulse of a hold starts 268-269 ms after the first (four holds, two
     * keys). An arrow pulse that starts then is not a new press by itself. */
    config->release_ms = 120;
    config->first_repeat_ms = 268;
    config->repeat_ms = 230;
    config->long_ok = C2P_BTN_PS;
    config->long_ok_ms = 800;
    config->min_hold_ms = 50;
    config->max_hold_ms = 15000;
    config->dismiss_prompt = true;
    config->quiet_in_menus = true;
    config->web = true;
    config->web_port = 8420;
}

static bool parse_number(const char *text, unsigned long limit, unsigned long *value)
{
    if (*text < '0' || *text > '9')
        return false;
    char *end = NULL;
    *value = strtoul(text, &end, 10);
    return *end == '\0' && *value <= limit;
}

static bool parse_flag(const char *text, bool *value)
{
    if (strcmp(text, "0") != 0 && strcmp(text, "1") != 0)
        return false;
    *value = text[0] == '1';
    return true;
}

bool c2p_button_from_name(const char *text, uint32_t *bit)
{
    for (size_t index = 0; index < BUTTON_NAMES; index++)
    {
        if (strcmp(text, button_names[index].name) == 0)
        {
            *bit = button_names[index].bit;
            return true;
        }
    }
    return false;
}

const char *c2p_button_at(size_t index, uint32_t *bit)
{
    if (index >= BUTTON_NAMES)
        return NULL;
    *bit = button_names[index].bit;
    return button_names[index].name;
}

static bool parse_button(const char *text, uint32_t *bit)
{
    if (strcmp(text, "none") == 0)
    {
        *bit = 0;
        return true;
    }
    return c2p_button_from_name(text, bit);
}

int c2p_config_line(c2p_config *config, const char *line)
{
    /* Copy without blanks, up to a comment. */
    char text[96];
    size_t used = 0;
    for (; *line != '\0' && *line != '#'; line++)
    {
        if (*line == ' ' || *line == '\t' || *line == '\r' || *line == '\n')
            continue;
        if (used + 1 >= sizeof(text))
            return -1;
        text[used++] = *line;
    }
    text[used] = '\0';
    if (used == 0)
        return 0;

    char *value = strchr(text, '=');
    if (value == NULL)
        return -1;
    *value++ = '\0';

    unsigned long number = 0;
    if (strncmp(text, "code.", 5) == 0)
    {
        uint32_t bit = 0;
        /* Code 0 means "no key": mapping it would hold a button for ever. */
        if (!parse_number(text + 5, C2P_CODES - 1, &number) || number == 0 ||
            !parse_button(value, &bit))
            return -1;
        config->code_to_button[number] = bit;
        return 0;
    }
    if (strncmp(text, "bit.", 4) == 0)
    {
        if (!parse_number(text + 4, 30, &number) || bit_key((unsigned)number) < C2P_KEY_BIT)
            return -1;
        return parse_button(value, &config->code_to_button[bit_key((unsigned)number)]) ? 0 : -1;
    }
    if (strncmp(text, "arrow.", 6) == 0)
    {
        for (size_t index = 0; index < REMOTE_BITS; index++)
            if (remote_bits[index].arrow != NULL && strcmp(text + 6, remote_bits[index].arrow) == 0)
                return parse_button(value, &config->code_to_button[remote_bits[index].key]) ? 0 : -1;
        return -1;
    }
    if (strcmp(text, "map") == 0 && strcmp(value, "clear") == 0)
    {
        memset(config->code_to_button, 0, sizeof(config->code_to_button));
        return 0;
    }
    if (strcmp(text, "mode") == 0 && (strcmp(value, "custom") == 0 || strcmp(value, "default") == 0))
    {
        config->custom_mode = value[0] == 'c';
        return 0;
    }
    if (strcmp(text, "web") == 0)
        return parse_flag(value, &config->web) ? 0 : -1;
    if (strcmp(text, "web_port") == 0 && parse_number(value, 65535, &number) && number >= 1024)
    {
        config->web_port = (uint32_t)number;
        return 0;
    }
    if (strcmp(text, "release_ms") == 0 && parse_number(value, 1000, &number))
    {
        config->release_ms = (uint32_t)number;
        return 0;
    }
    if (strcmp(text, "first_repeat_ms") == 0 && parse_number(value, 1000, &number))
    {
        config->first_repeat_ms = (uint32_t)number;
        return 0;
    }
    if (strcmp(text, "repeat_ms") == 0 && parse_number(value, 1000, &number))
    {
        config->repeat_ms = (uint32_t)number;
        return 0;
    }
    if (strcmp(text, "long_ok") == 0)
        return parse_button(value, &config->long_ok) ? 0 : -1;
    if (strcmp(text, "long_ok_ms") == 0 && parse_number(value, 10000, &number) && number >= 300)
    {
        config->long_ok_ms = (uint32_t)number;
        return 0;
    }
    if (strcmp(text, "min_hold_ms") == 0 && parse_number(value, 1000, &number))
    {
        config->min_hold_ms = (uint32_t)number;
        return 0;
    }
    if (strcmp(text, "max_hold_ms") == 0 && parse_number(value, 600000, &number))
    {
        config->max_hold_ms = (uint32_t)number;
        return 0;
    }
    if (strcmp(text, "forward_intercepted") == 0)
        return parse_flag(value, &config->forward_intercepted) ? 0 : -1;
    if (strcmp(text, "quiet_in_menus") == 0)
        return parse_flag(value, &config->quiet_in_menus) ? 0 : -1;
    if (strcmp(text, "dismiss_prompt") == 0)
        return parse_flag(value, &config->dismiss_prompt) ? 0 : -1;
    if (strcmp(text, "trust_pad_check") == 0)
        return parse_flag(value, &config->trust_pad_check) ? 0 : -1;
    return -1;
}

static const char *button_name(uint32_t bit)
{
    for (size_t index = 0; index < BUTTON_NAMES; index++)
        if (button_names[index].bit == bit)
            return button_names[index].name;
    return "none";
}

bool c2p_config_write_map(const c2p_config *config, FILE *file)
{
    fprintf(file, "mode=%s\nmap=clear\n", config->custom_mode ? "custom" : "default");
    for (size_t index = 0; index < REMOTE_BITS; index++)
        if (remote_bits[index].arrow != NULL)
            fprintf(file, "arrow.%s=%s\n", remote_bits[index].arrow,
                    button_name(config->code_to_button[remote_bits[index].key]));
    for (int code = 1; code < C2P_CODES; code++)
        if (config->code_to_button[code] != 0)
            fprintf(file, "code.%d=%s\n", code, button_name(config->code_to_button[code]));
    for (int key = C2P_KEY_BIT; key < C2P_KEYS; key++)
        if (config->code_to_button[key] != 0)
            fprintf(file, "bit.%d=%s\n", key - C2P_KEY_BIT, button_name(config->code_to_button[key]));
    fprintf(file, "long_ok=%s\n", button_name(config->long_ok));
    return fflush(file) == 0 && ferror(file) == 0;
}

int c2p_sample_key(const c2p_config *config, const c2p_remote_sample *sample)
{
    if (!sample->valid ||
        ((sample->buttons & C2P_BTN_INTERCEPTED) != 0 && !config->forward_intercepted))
        return 0;
    if (sample->code != 0)
        return sample->code;
    for (size_t index = 0; index < REMOTE_BITS; index++)
        if ((sample->buttons & remote_bits[index].bit) != 0)
            return remote_bits[index].key;
    for (unsigned index = 0; index < 31; index++)
        if ((sample->buttons & UINT32_C(1) << index) != 0)
            return bit_key(index);
    return 0;
}

uint32_t c2p_decode(const c2p_config *config, uint32_t buttons, uint8_t code)
{
    /* A key may arrive as a bit, as a code, or as both. OR makes that one press. */
    uint32_t out = code != 0 ? config->code_to_button[code] : 0;
    for (unsigned index = 0; index < 31; index++)
        if ((buttons & UINT32_C(1) << index) != 0)
            out |= config->code_to_button[bit_key(index)];
    return out;
}

void c2p_reset(c2p_state *state)
{
    memset(state, 0, sizeof(*state));
}

#define DPAD (C2P_BTN_UP | C2P_BTN_DOWN | C2P_BTN_LEFT | C2P_BTN_RIGHT)
#define TAP_MS 80
/* The bridge samples every 8 ms or so, so 268 can read as 260 to 276. Real taps came
 * 276 ms apart too (probe-001.log), so this stays just below that. */
#define FIRST_REPEAT_SLACK_MS 7
/* A skipped pulse longer than this (they are 70 ms) is a steady hold after all. */
#define SKIP_MAX_MS 120

static void start_tap(c2p_state *state, uint32_t button, uint64_t now_ms)
{
    state->tap = button;
    state->tap_until = now_ms + TAP_MS;
}

/* OK means two things, so it is sent only once it is known which: a tap when it
 * has been released for repeat_ms, or long_ok as soon as it was held long enough.
 * Returns the other keys of the sample. */
static uint32_t take_ok(c2p_state *state, const c2p_config *config,
                        const c2p_remote_sample *sample, uint64_t now_ms)
{
    if (state->ok_active && state->quiet)
        state->ok_quiet = true;
    const bool down = sample->code == C2P_CODE_OK || (sample->buttons & C2P_BTN_CROSS) != 0;
    const uint32_t others = c2p_decode(config, sample->buttons & ~C2P_BTN_CROSS,
                                       sample->code == C2P_CODE_OK ? 0 : sample->code);
    if (down)
    {
        if (!state->ok_active)
        {
            state->ok_active = true;
            state->ok_fired = false;
            state->ok_quiet = false;
            state->ok_start = now_ms;
        }
        state->ok_last = now_ms;
        state->ok_quiet = state->ok_quiet || state->quiet;
        if (!state->ok_fired && now_ms - state->ok_start >= config->long_ok_ms)
        {
            state->ok_fired = true;
            start_tap(state, config->long_ok, now_ms);
        }
    }
    else if (state->ok_active && (others != 0 || now_ms - state->ok_last >= config->repeat_ms))
    {
        state->ok_active = false;
        if (!state->ok_fired && !state->ok_quiet)
            start_tap(state, config->code_to_button[C2P_CODE_OK], now_ms);
    }
    return others;
}

/* An arrow held slightly too long sends a second pulse and would move twice. Leave
 * that pulse out. If more pulses follow, the key is really held: press then. */
static bool skip_pulse(c2p_state *state, const c2p_config *config, unsigned index, bool was_down,
                       uint64_t now_ms)
{
    const uint32_t bit = UINT32_C(1) << index;
    if ((state->skipped & bit) != 0)
    {
        if (was_down && now_ms - state->skipped_at[index] < SKIP_MAX_MS)
            return true;
        state->skipped &= ~bit;
        return false;
    }
    const uint64_t since = now_ms - state->pressed_at[index];
    if ((bit & DPAD) == 0 || config->first_repeat_ms == 0 || state->pressed_at[index] == 0 ||
        since + FIRST_REPEAT_SLACK_MS < config->first_repeat_ms ||
        since > config->first_repeat_ms + FIRST_REPEAT_SLACK_MS)
        return false;
    state->skipped |= bit;
    state->skipped_at[index] = now_ms;
    return true;
}

/* The console's own screens read the arrows, OK and Back themselves, so a pad press
 * would be a second one. Leave those keys out there, and afterwards until they were
 * released: the Back that closes the PS menu must not reach the app behind it.
 * Other keys, and the long press of OK, still work. */
static void leave_to_console(c2p_state *state, const c2p_config *config, c2p_remote_sample *sample,
                             uint64_t now_ms)
{
    const uint32_t pad = pad_bits();
    const bool native = (sample->buttons & pad) != 0 ||
                        sample->code == C2P_CODE_OK || sample->code == C2P_CODE_BACK ||
                        sample->code == C2P_CODE_MENU;
    if (sample->system_front)
    {
        if (!state->quiet)
        {
            state->out = 0;
            if (state->tap != config->long_ok)
                state->tap_until = 0;
        }
        state->quiet = true;
        state->quiet_at = now_ms;
    }
    else if (state->quiet && native)
        state->quiet_at = now_ms;
    else if (state->quiet && now_ms - state->quiet_at >= config->repeat_ms)
        state->quiet = false;
    if (!state->quiet)
        return;
    const bool ok = config->long_ok != 0 &&
                    (sample->code == C2P_CODE_OK || (sample->buttons & C2P_BTN_CROSS) != 0);
    sample->buttons &= ~pad;
    if (native)
        sample->code = ok ? C2P_CODE_OK : 0;
}

uint32_t c2p_update(c2p_state *state, const c2p_config *config, const c2p_remote_sample *sample,
                    uint64_t now_ms)
{
    if (!sample->valid ||
        ((sample->buttons & C2P_BTN_INTERCEPTED) != 0 && !config->forward_intercepted))
    {
        /* The remote is gone, or its input belongs to the system. Let go now, and
         * wait for a neutral sample so that a key held across the change (OK on a
         * system menu, say) is not pressed again in the app. */
        c2p_reset(state);
        return 0;
    }

    if (!state->armed)
    {
        /* Neutral means no key at all, mapped or not. */
        state->armed = sample->code == 0 && (sample->buttons & pad_bits()) == 0;
        return 0;
    }

    c2p_remote_sample mine = *sample;
    leave_to_console(state, config, &mine, now_ms);
    const uint32_t raw = config->long_ok != 0 ? take_ok(state, config, &mine, now_ms)
                                              : c2p_decode(config, mine.buttons, mine.code);

    /* A remote sends one key at a time. When another key starts, the previous one
     * ends at once and does not overlap it during its release delay. */
    if ((raw & ~state->seen & ~state->out) != 0)
        state->out &= raw;
    const uint32_t before = state->seen;
    state->seen = raw;

    for (unsigned index = 0; index < 32; index++)
    {
        const uint32_t bit = UINT32_C(1) << index;
        if ((raw & bit) != 0)
        {
            state->last_seen[index] = now_ms;
            if ((state->expired & bit) != 0)
                continue;
            if ((state->out & bit) == 0)
            {
                if (skip_pulse(state, config, index, (before & bit) != 0, now_ms))
                    continue;
                state->out |= bit;
                state->pressed_at[index] = now_ms;
            }
            else if (config->max_hold_ms != 0 &&
                     now_ms - state->pressed_at[index] >= config->max_hold_ms)
            {
                /* Probably a lost release. */
                state->out &= ~bit;
                state->expired |= bit;
            }
            continue;
        }
        /* Absent: a gap shorter than release_ms is the same press. */
        const uint32_t gap = (bit & DPAD) == 0 && config->repeat_ms > config->release_ms
                                 ? config->repeat_ms
                                 : config->release_ms;
        if (now_ms - state->last_seen[index] < gap)
            continue;
        state->expired &= ~bit;
        state->skipped &= ~bit;
        if ((state->out & bit) != 0 && now_ms - state->pressed_at[index] >= config->min_hold_ms)
            state->out &= ~bit;
    }
    return state->out | (now_ms < state->tap_until ? state->tap : 0);
}

/* Source: PS5-SDL SDL_ps5remote.c, remote_key_map and its comments. */
const char *c2p_code_name(uint8_t code)
{
    static const char *const names[] = {
        [0] = "none",       [1] = "1",           [2] = "2",          [3] = "3",
        [4] = "4",          [5] = "5",           [6] = "6",          [7] = "7",
        [8] = "8",          [9] = "9",           [10] = "0",         [11] = "11",
        [12] = "12",        [13] = "ok",         [15] = "back",      [18] = "menu",
        [20] = "previous",  [21] = "next",       [22] = "play",      [23] = "rewind",
        [24] = "forward",   [25] = "stop",       [26] = "pause",     [27] = "context-menu",
        [30] = "subtitle",  [31] = "audio",      [32] = "camera",    [33] = "display",
        [36] = "blue",      [37] = "red",        [38] = "green",     [39] = "yellow",
        [40] = "period",    [41] = "page-up",    [42] = "page-down", [43] = "prev",
        [44] = "guide",     [45] = "play/pause",
    };
    if (code >= sizeof(names) / sizeof(names[0]) || names[code] == NULL)
        return "UNKNOWN";
    return names[code];
}

const char *c2p_key_text(int key, char *text, size_t size)
{
    for (size_t index = 0; index < REMOTE_BITS; index++)
        if (remote_bits[index].arrow != NULL && remote_bits[index].key == key)
        {
            snprintf(text, size, "%s arrow", remote_bits[index].arrow);
            return text;
        }
    if (key >= C2P_KEY_BIT && key < C2P_KEYS)
    {
        const char *const pad = button_name(UINT32_C(1) << (key - C2P_KEY_BIT));
        if (strcmp(pad, "none") == 0)
            snprintf(text, size, "signal %d", key - C2P_KEY_BIT);
        else
            snprintf(text, size, "%s key", pad);
        return text;
    }
    const char *const name = key >= 0 && key < C2P_CODES ? c2p_code_name((uint8_t)key) : "UNKNOWN";
    if (strcmp(name, "UNKNOWN") == 0)
        snprintf(text, size, "button %d", key);
    else
        snprintf(text, size, "%s", name);
    return text;
}

const char *c2p_buttons_text(uint32_t buttons, char *text, size_t size)
{
    size_t used = 0;
    if (size == 0)
        return text;
    text[0] = '\0';
    for (size_t index = 0; index < BUTTON_NAMES && used < size; index++)
    {
        if ((buttons & button_names[index].bit) == 0)
            continue;
        const int step =
            snprintf(text + used, size - used, "%s%s", used > 0 ? "+" : "", button_names[index].name);
        if (step < 0)
            break;
        used += (size_t)step;
    }
    if (used == 0)
        snprintf(text, size, "-");
    return text;
}
