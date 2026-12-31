/*
 * ps5-cec2pad - host tests for src/mapping.c.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "../src/mapping.h"

#include <string.h>

#include "check.h"

static c2p_config config;
static c2p_state state;
static uint64_t now;
static bool system_front;

static void start(void)
{
    c2p_config_defaults(&config);
    /* The basic tests take one gap for every key, and OK at once. */
    config.repeat_ms = 0;
    config.first_repeat_ms = 0;
    config.long_ok = 0;
    c2p_reset(&state);
    now = 1000;
    system_front = false;
}

/* Feed the same sample every 4 ms for that long; returns the last output. */
static uint32_t feed(uint32_t buttons, uint8_t code, unsigned ms)
{
    const c2p_remote_sample sample = {.valid = true, .buttons = buttons, .code = code,
                                      .system_front = system_front};
    uint32_t out = 0;
    for (unsigned at = 0; at < ms; at += 4, now += 4)
        out = c2p_update(&state, &config, &sample, now);
    return out;
}

static uint32_t lose(void)
{
    const c2p_remote_sample sample = {.valid = false};
    now += 4;
    return c2p_update(&state, &config, &sample, now);
}

/* Like feed, counting the presses of one button. */
static int count_presses(uint32_t buttons, uint8_t code, unsigned ms, uint32_t bit, uint32_t *held)
{
    int presses = 0;
    for (unsigned at = 0; at < ms; at += 4)
    {
        const uint32_t out = feed(buttons, code, 4);
        if ((out & bit) != 0 && (*held & bit) == 0)
            presses++;
        *held = out;
    }
    return presses;
}

static void test_decode(void)
{
    start();
    CHECK(c2p_decode(&config, C2P_BTN_UP, 0) == C2P_BTN_UP);
    CHECK(c2p_decode(&config, C2P_BTN_DOWN, 0) == C2P_BTN_DOWN);
    CHECK(c2p_decode(&config, C2P_BTN_LEFT, 0) == C2P_BTN_LEFT);
    CHECK(c2p_decode(&config, C2P_BTN_RIGHT, 0) == C2P_BTN_RIGHT);
    CHECK(c2p_decode(&config, 0, C2P_CODE_OK) == C2P_BTN_CROSS);
    CHECK(c2p_decode(&config, 0, C2P_CODE_BACK) == C2P_BTN_CIRCLE);
    CHECK(c2p_decode(&config, 0, C2P_CODE_PLAY_PAUSE) == 0);
    CHECK(c2p_decode(&config, 0, 255) == 0);
    /* The same key as a bit and as a code is one button. */
    CHECK(c2p_decode(&config, C2P_BTN_CROSS, C2P_CODE_OK) == C2P_BTN_CROSS);
    /* Flags and buttons a remote does not have never reach the pad. */
    CHECK(c2p_decode(&config, C2P_BTN_INTERCEPTED | C2P_BTN_PS | C2P_BTN_L1, 0) == C2P_BTN_L1);
}

static void test_press_and_release(void)
{
    start();
    CHECK(feed(0, 0, 20) == 0);
    CHECK(feed(0, C2P_CODE_OK, 4) == C2P_BTN_CROSS); /* on the first sample */
    CHECK(feed(0, C2P_CODE_OK, 200) == C2P_BTN_CROSS);
    CHECK(feed(0, 0, 200) == 0);
    CHECK(feed(C2P_BTN_LEFT, 0, 100) == C2P_BTN_LEFT);
    CHECK(feed(0, 0, 200) == 0);
}

static void test_held_is_one_press(void)
{
    start();
    uint32_t held = feed(0, 0, 20);
    CHECK(count_presses(C2P_BTN_DOWN, 0, 3000, C2P_BTN_DOWN, &held) == 1);
    CHECK(held == C2P_BTN_DOWN);

    /* A TV that repeats the key with short gaps still makes one press. */
    start();
    held = feed(0, 0, 20);
    int presses = 0;
    for (int repeat = 0; repeat < 10; repeat++)
    {
        presses += count_presses(0, C2P_CODE_OK, 100, C2P_BTN_CROSS, &held);
        presses += count_presses(0, 0, 20, C2P_BTN_CROSS, &held);
    }
    CHECK(presses == 1);
    CHECK(feed(0, 0, 100) == 0);
}

static void test_two_taps_are_two_presses(void)
{
    start();
    uint32_t held = feed(0, 0, 20);
    int presses = count_presses(0, C2P_CODE_OK, 80, C2P_BTN_CROSS, &held);
    presses += count_presses(0, 0, 200, C2P_BTN_CROSS, &held);
    presses += count_presses(0, C2P_CODE_OK, 80, C2P_BTN_CROSS, &held);
    presses += count_presses(0, 0, 200, C2P_BTN_CROSS, &held);
    CHECK(presses == 2);
    CHECK(held == 0);
}

static void test_held_key_pulses(void)
{
    /* probe-001.log timing: a held key repeats as ~70 ms pulses with ~95 ms gaps.
     * With the default release_ms they are one held press, not eleven taps. */
    start();
    uint32_t held = feed(0, 0, 20);
    int presses = 0;
    for (int pulse = 0; pulse < 11; pulse++)
    {
        presses += count_presses(C2P_BTN_RIGHT, 0, 72, C2P_BTN_RIGHT, &held);
        presses += count_presses(0, 0, 96, C2P_BTN_RIGHT, &held);
    }
    CHECK(presses == 1);
    CHECK(held != 0);
    CHECK(feed(0, 0, 200) == 0);
}

static void start_defaults(void)
{
    start();
    c2p_config_defaults(&config);
}

/* A held key as this TV sends it: 70 ms, a 200 ms gap, then 70 ms every 165 ms. */
static int hold_pulses(uint32_t buttons, uint8_t code, int pulses, uint32_t bit, uint32_t *held)
{
    int presses = 0;
    for (int pulse = 0; pulse < pulses; pulse++)
    {
        presses += count_presses(buttons, code, 72, bit, held);
        if (pulse + 1 < pulses)
            presses += count_presses(0, 0, pulse == 0 ? 200 : 96, bit, held);
    }
    return presses + count_presses(0, 0, 600, bit, held);
}

static void test_real_holds(void)
{
    start_defaults();
    uint32_t held = feed(0, 0, 20);
    CHECK(hold_pulses(0, C2P_CODE_BACK, 9, C2P_BTN_CIRCLE, &held) == 1);
    CHECK(held == 0);
    /* An arrow moves once, then holds. */
    CHECK(hold_pulses(C2P_BTN_RIGHT, 0, 11, C2P_BTN_RIGHT, &held) == 2);
    CHECK(held == 0);
    /* Held a little too long: two pulses, one move. */
    CHECK(hold_pulses(C2P_BTN_RIGHT, 0, 2, C2P_BTN_RIGHT, &held) == 1);
    CHECK(held == 0);
    CHECK(hold_pulses(C2P_BTN_RIGHT, 0, 1, C2P_BTN_RIGHT, &held) == 1);
    /* The taps of probe-001.log at 109.766 s: starts 412, 276, 220 and 228 ms
     * apart. 276 is just outside the window of a held key. */
    static const int gaps[] = {344, 208, 152, 160, 600};
    int taps = 0;
    for (size_t tap = 0; tap < sizeof(gaps) / sizeof(gaps[0]); tap++)
    {
        taps += count_presses(C2P_BTN_DOWN, 0, 68, C2P_BTN_DOWN, &held);
        taps += count_presses(0, 0, (uint64_t)gaps[tap], C2P_BTN_DOWN, &held);
    }
    CHECK(taps == 5);
    /* A steady hold, for a TV that does not pulse, is one press. */
    CHECK(count_presses(C2P_BTN_UP, 0, 1000, C2P_BTN_UP, &held) == 1);
    CHECK(count_presses(0, 0, 600, C2P_BTN_UP, &held) == 0);
    /* Quick arrow taps stay separate. */
    int presses = 0;
    for (int tap = 0; tap < 4; tap++)
    {
        presses += count_presses(C2P_BTN_DOWN, 0, 68, C2P_BTN_DOWN, &held);
        presses += count_presses(0, 0, 152, C2P_BTN_DOWN, &held);
    }
    CHECK(presses == 4);
}

static void test_long_ok(void)
{
    start_defaults();
    uint32_t held = feed(0, 0, 20);
    /* A tap is Cross once, and never PS. */
    const c2p_state before = state;
    const uint64_t at = now;
    CHECK(hold_pulses(0, C2P_CODE_OK, 1, C2P_BTN_CROSS, &held) == 1);
    state = before;
    now = at;
    held = 0;
    CHECK(hold_pulses(0, C2P_CODE_OK, 1, C2P_BTN_PS, &held) == 0);

    /* A long press is PS once, and never Cross. */
    start_defaults();
    held = feed(0, 0, 20);
    CHECK(hold_pulses(0, C2P_CODE_OK, 15, C2P_BTN_PS, &held) == 1);
    CHECK(held == 0);
    start_defaults();
    held = feed(0, 0, 20);
    CHECK(hold_pulses(0, C2P_CODE_OK, 15, C2P_BTN_CROSS, &held) == 0);

    /* The same if the TV reports a steady hold. */
    start_defaults();
    held = feed(0, 0, 20);
    CHECK(count_presses(0, C2P_CODE_OK, 2000, C2P_BTN_PS, &held) == 1);
    CHECK(feed(0, 0, 600) == 0);

    /* Losing the remote half way sends nothing. */
    start_defaults();
    feed(0, 0, 20);
    feed(0, C2P_CODE_OK, 400);
    CHECK(lose() == 0);
    CHECK(feed(0, 0, 600) == 0);

    CHECK(c2p_config_line(&config, "long_ok=none") == 0 && config.long_ok == 0);
    CHECK(c2p_config_line(&config, "long_ok=ps") == 0 && config.long_ok == C2P_BTN_PS);
    CHECK(c2p_config_line(&config, "long_ok_ms=1200") == 0 && config.long_ok_ms == 1200);
    CHECK(c2p_config_line(&config, "long_ok_ms=100") == -1);
    CHECK(c2p_config_line(&config, "repeat_ms=250") == 0 && config.repeat_ms == 250);
}

static int all_presses(uint32_t buttons, uint8_t code, unsigned ms)
{
    int changes = 0;
    uint32_t held = 0;
    for (unsigned at = 0; at < ms; at += 4)
    {
        const uint32_t out = feed(buttons, code, 4);
        if ((out & ~held) != 0)
            changes++;
        held = out;
    }
    return changes;
}

static void test_console_screens(void)
{
    /* On the home screen the console moves by itself: press nothing. */
    start_defaults();
    config.code_to_button[23] = C2P_BTN_L1;
    system_front = true;
    feed(0, 0, 400);
    static const struct
    {
        uint32_t buttons;
        uint8_t code;
    } keys[] = {{C2P_BTN_LEFT, 0}, {C2P_BTN_UP, 0}, {0, C2P_CODE_OK}, {0, C2P_CODE_BACK}};
    for (size_t key = 0; key < sizeof(keys) / sizeof(keys[0]); key++)
    {
        CHECK(all_presses(keys[key].buttons, keys[key].code, 72) == 0);
        CHECK(all_presses(0, 0, 600) == 0);
    }
    /* Keys the console does not use there, and the long press, still work. */
    uint32_t held = 0;
    CHECK(hold_pulses(0, 23, 5, C2P_BTN_L1, &held) == 1);
    CHECK(hold_pulses(0, C2P_CODE_OK, 9, C2P_BTN_PS, &held) == 1);

    /* OK starts an app: that OK must not press Cross in it. */
    CHECK(all_presses(0, C2P_CODE_OK, 72) == 0);
    system_front = false;
    CHECK(all_presses(0, 0, 600) == 0);
    /* After that the app gets every key. */
    held = 0;
    CHECK(hold_pulses(0, C2P_CODE_OK, 1, C2P_BTN_CROSS, &held) == 1);
    CHECK(hold_pulses(C2P_BTN_LEFT, 0, 1, C2P_BTN_LEFT, &held) == 1);

    /* Back closes the PS menu while it is still down, or held. */
    system_front = true;
    CHECK(all_presses(0, C2P_CODE_BACK, 40) == 0);
    system_front = false;
    CHECK(all_presses(0, C2P_CODE_BACK, 32) == 0);
    CHECK(all_presses(0, 0, 200) == 0);
    CHECK(all_presses(0, C2P_CODE_BACK, 72) == 0);
    CHECK(all_presses(0, 0, 400) == 0);
    held = 0;
    CHECK(hold_pulses(0, C2P_CODE_BACK, 1, C2P_BTN_CIRCLE, &held) == 1);

    /* The menu opens during a press: let go at once, and an OK is not sent late. */
    CHECK(feed(C2P_BTN_DOWN, 0, 20) == C2P_BTN_DOWN);
    system_front = true;
    CHECK(feed(C2P_BTN_DOWN, 0, 4) == 0);
    system_front = false;
    feed(0, 0, 600);
    feed(0, C2P_CODE_OK, 72);
    system_front = true;
    CHECK(all_presses(0, 0, 600) == 0);

    /* The long press opens the menu in the middle of its own PS tap. */
    system_front = false;
    feed(0, 0, 600);
    CHECK(feed(0, C2P_CODE_OK, 820) == C2P_BTN_PS);
    system_front = true;
    CHECK(feed(0, C2P_CODE_OK, 8) == C2P_BTN_PS);
    CHECK(feed(0, C2P_CODE_OK, 100) == 0);
    CHECK(all_presses(0, C2P_CODE_OK, 1500) == 0);
    CHECK(all_presses(0, 0, 600) == 0);

    CHECK(c2p_config_line(&config, "quiet_in_menus=0") == 0 && !config.quiet_in_menus);
}

/* Keys this TV does not have. */
static void test_other_remotes(void)
{
    start_defaults();
    char text[32];
    c2p_remote_sample sample = {.valid = true, .code = 200};
    /* Every code but 0 is a key, named or not. */
    for (int code = 1; code < C2P_CODES; code++)
    {
        sample.code = (uint8_t)code;
        CHECK(c2p_sample_key(&config, &sample) == code);
    }
    CHECK(strcmp(c2p_key_text(200, text, sizeof(text)), "button 200") == 0);
    /* So is every bit but the flag, each with a key of its own. */
    bool used[C2P_KEYS] = {false};
    sample.code = 0;
    for (unsigned bit = 0; bit < 31; bit++)
    {
        sample.buttons = UINT32_C(1) << bit;
        const int key = c2p_sample_key(&config, &sample);
        CHECK(key > 0 && key < C2P_KEYS && !used[key]);
        used[key] = true;
        const uint32_t before = config.code_to_button[key];
        config.code_to_button[key] = C2P_BTN_R3;
        CHECK(c2p_decode(&config, sample.buttons, 0) == C2P_BTN_R3);
        config.code_to_button[key] = before;
    }
    sample.buttons = C2P_BTN_INTERCEPTED;
    config.forward_intercepted = true;
    CHECK(c2p_sample_key(&config, &sample) == 0);
    config.forward_intercepted = false;

    CHECK(c2p_decode(&config, C2P_BTN_SQUARE, 0) == C2P_BTN_SQUARE);
    CHECK(c2p_decode(&config, C2P_BTN_PS, 0) == 0);
    CHECK(strcmp(c2p_key_text(C2P_KEY_BIT + 15, text, sizeof(text)), "square key") == 0);
    CHECK(strcmp(c2p_key_text(C2P_KEY_BIT + 25, text, sizeof(text)), "signal 25") == 0);
    CHECK(c2p_config_line(&config, "bit.25=l1") == 0);
    CHECK(c2p_decode(&config, UINT32_C(1) << 25, 0) == C2P_BTN_L1);
    CHECK(c2p_config_line(&config, "bit.31=l1") == -1);
    CHECK(c2p_config_line(&config, "bit.4=l1") == -1); /* that is arrow.up */
}

static void test_short_tap_is_stretched(void)
{
    start();
    config.release_ms = 0;
    feed(0, 0, 20);
    const uint64_t pressed = now;
    CHECK(feed(0, C2P_CODE_OK, 4) == C2P_BTN_CROSS);
    while (feed(0, 0, 4) != 0 && now - pressed < 1000)
        continue;
    CHECK(now - pressed >= config.min_hold_ms);
    CHECK(now - pressed <= config.min_hold_ms + 12);
}

static void test_next_key_ends_the_last(void)
{
    start();
    feed(0, 0, 20);
    feed(0, C2P_CODE_OK, 8);
    CHECK(feed(0, C2P_CODE_BACK, 4) == C2P_BTN_CIRCLE);
    CHECK(feed(C2P_BTN_UP, 0, 4) == C2P_BTN_UP);
}

static void test_lost_remote_releases_at_once(void)
{
    start();
    feed(0, 0, 20);
    CHECK(feed(C2P_BTN_UP, 0, 40) == C2P_BTN_UP);
    CHECK(lose() == 0);
    /* Still held when it comes back: not a new press until it was released. */
    CHECK(feed(C2P_BTN_UP, 0, 200) == 0);
    CHECK(feed(0, 0, 20) == 0);
    CHECK(feed(C2P_BTN_UP, 0, 20) == C2P_BTN_UP);
}

static void test_held_at_start_is_ignored(void)
{
    start();
    CHECK(feed(0, C2P_CODE_OK, 500) == 0);
    CHECK(feed(0, 0, 8) == 0);
    CHECK(feed(0, C2P_CODE_OK, 8) == C2P_BTN_CROSS);
}

static void test_intercepted(void)
{
    start();
    feed(0, 0, 20);
    CHECK(feed(C2P_BTN_DOWN, 0, 40) == C2P_BTN_DOWN);
    CHECK(feed(C2P_BTN_DOWN | C2P_BTN_INTERCEPTED, 0, 4) == 0);
    CHECK(feed(C2P_BTN_INTERCEPTED, C2P_CODE_OK, 100) == 0);
    /* OK chose something on a system menu: the app must not get it too. */
    CHECK(feed(0, C2P_CODE_OK, 100) == 0);
    CHECK(feed(0, 0, 8) == 0);
    CHECK(feed(0, C2P_CODE_OK, 8) == C2P_BTN_CROSS);

    start();
    config.forward_intercepted = true;
    feed(C2P_BTN_INTERCEPTED, 0, 20);
    CHECK(feed(C2P_BTN_INTERCEPTED | C2P_BTN_DOWN, 0, 8) == C2P_BTN_DOWN); /* flag dropped */
}

static void test_lost_release(void)
{
    start();
    config.max_hold_ms = 1000;
    feed(0, 0, 20);
    CHECK(feed(C2P_BTN_DOWN, 0, 900) == C2P_BTN_DOWN);
    CHECK(feed(C2P_BTN_DOWN, 0, 3000) == 0); /* let go, and not pressed again */
    CHECK(feed(0, 0, 200) == 0);
    CHECK(feed(C2P_BTN_DOWN, 0, 8) == C2P_BTN_DOWN);

    start();
    config.max_hold_ms = 0;
    feed(0, 0, 20);
    CHECK(feed(C2P_BTN_DOWN, 0, 60000) == C2P_BTN_DOWN);
}

static void test_config(void)
{
    start();
    CHECK(c2p_config_line(&config, "") == 0);
    CHECK(c2p_config_line(&config, "  # a comment\n") == 0);
    CHECK(c2p_config_line(&config, "code.45=ps") == 0 && config.code_to_button[45] == C2P_BTN_PS);
    CHECK(c2p_config_line(&config, "code.45 = cross   # play/pause\r\n") == 0);
    CHECK(config.code_to_button[45] == C2P_BTN_CROSS);
    CHECK(c2p_config_line(&config, "code.15=none") == 0);
    CHECK(config.code_to_button[15] == 0);
    CHECK(c2p_config_line(&config, "release_ms=40") == 0 && config.release_ms == 40);
    CHECK(c2p_config_line(&config, "min_hold_ms=60") == 0 && config.min_hold_ms == 60);
    CHECK(c2p_config_line(&config, "max_hold_ms=0") == 0 && config.max_hold_ms == 0);
    CHECK(c2p_config_line(&config, "forward_intercepted=1") == 0 && config.forward_intercepted);
    CHECK(c2p_config_line(&config, "dismiss_prompt=0") == 0 && !config.dismiss_prompt);
    CHECK(c2p_config_line(&config, "trust_pad_check=1") == 0 && config.trust_pad_check);

    const c2p_config before = config;
    CHECK(c2p_config_line(&config, "code.0=cross") == -1);
    CHECK(c2p_config_line(&config, "code.256=cross") == -1);
    CHECK(c2p_config_line(&config, "code.=cross") == -1);
    CHECK(c2p_config_line(&config, "code.-1=cross") == -1);
    CHECK(c2p_config_line(&config, "code.45=bogus") == -1);
    CHECK(c2p_config_line(&config, "release_ms=5000") == -1);
    CHECK(c2p_config_line(&config, "release_ms=") == -1);
    CHECK(c2p_config_line(&config, "dismiss_prompt=yes") == -1);
    CHECK(c2p_config_line(&config, "unknown=1") == -1);
    CHECK(c2p_config_line(&config, "nonsense") == -1);
    char longest[300];
    memset(longest, 'x', sizeof(longest) - 1);
    longest[sizeof(longest) - 1] = '\0';
    CHECK(c2p_config_line(&config, longest) == -1);
    CHECK(memcmp(&before, &config, sizeof(config)) == 0);
}

static void test_text(void)
{
    char text[64];
    CHECK(strcmp(c2p_buttons_text(0, text, sizeof(text)), "-") == 0);
    CHECK(strcmp(c2p_buttons_text(C2P_BTN_UP | C2P_BTN_CROSS, text, sizeof(text)), "up+cross") == 0);
    char small[6];
    c2p_buttons_text(0xffffffffu, small, sizeof(small));
    CHECK(strlen(small) == 5);
    CHECK(strcmp(c2p_code_name(45), "play/pause") == 0);
    CHECK(strcmp(c2p_code_name(14), "UNKNOWN") == 0);
    CHECK(strcmp(c2p_code_name(255), "UNKNOWN") == 0);
}

int main(void)
{
    test_decode();
    test_press_and_release();
    test_held_is_one_press();
    test_two_taps_are_two_presses();
    test_held_key_pulses();
    test_real_holds();
    test_long_ok();
    test_console_screens();
    test_other_remotes();
    test_short_tap_is_stretched();
    test_next_key_ends_the_last();
    test_lost_remote_releases_at_once();
    test_held_at_start_is_ignored();
    test_intercepted();
    test_lost_release();
    test_config();
    test_text();
    return check_report("mapping");
}
