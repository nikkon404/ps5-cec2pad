/*
 * ps5-cec2pad bridge - the TV remote as a virtual DualSense.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * WAIT    no virtual pad exists. Stay here while a real controller is connected.
 * ACTIVE  the virtual pad exists and follows the remote. A real controller, a
 *         change of user or an error removes it and leaves this state.
 *
 * When it cannot be told whether a real controller is connected, the bridge stops
 * rather than guess.
 */
#include <stdio.h>
#include <string.h>
#include <sys/resource.h>
#include <unistd.h>

#include "../common/klog_reader.h"
#include "../common/log.h"
#include "../common/pads.h"
#include "../common/platform.h"
#include "../mapping.h"
#include "../version.h"
#include "front.h"
#include "vpad.h"
#include "web.h"

#define CONFIG_PATH C2P_DIR "/cec2pad.conf"
/* Written by the web panel. */
#define CUSTOM_PATH C2P_DIR "/custom.conf"

/* One turn per insert: more would only wake the console up. */
#define TICK_US 8000
/* DevLoop: PS5LOOP_INSERT_INTERVAL_US. A pad that goes quiet reads as gone. */
#define INSERT_MS 8
/* How long "no controller" must hold before a virtual pad is made. */
#define CLEAR_MS 3000
/* DevLoop tools/ps5loop.py (open_pad): the prompt comes up although the device is
 * bound; Circle from the pad itself, 1.5 s later and for 80 ms, closes it. */
#define PROMPT_AT_MS 1500
#define PROMPT_HOLD_MS 80
#define SETTLE_MS 400
#define TABLE_WAIT_MS 3000
#define INSERT_FAILURES 25
/* Give up when the pad keeps going away this soon: something is wrong, and each
 * new pad raises the console's prompt. */
#define SHORT_RUN_MS 10000
#define SHORT_RUNS 5

typedef enum outcome
{
    OUT_STOP,       /* asked to stop */
    OUT_ERROR,      /* cannot go on */
    OUT_CLEAR,      /* WAIT: no controller is connected */
    OUT_CONTROLLER, /* ACTIVE: a real controller connected */
    OUT_AGAIN       /* ACTIVE: the user changed or the system removed the pad */
} outcome;

typedef struct bridge
{
    c2p_config base;   /* defaults and cec2pad.conf */
    c2p_config custom; /* the same, with the panel's own mapping */
    panel panel;
    c2p_state state;
    ctl_tracker tracker;
    klog_reader klog;
    pad_port remote;
    vpad pad;
    uint64_t last_added_ms;
} bridge;

static void config_read(c2p_config *config, const char *path)
{
    FILE *const file = fopen(path, "r");
    if (file == NULL)
    {
        log_line("config: no %s", path);
        return;
    }
    char line[160];
    for (int number = 1; fgets(line, sizeof(line), file) != NULL; number++)
        if (c2p_config_line(config, line) != 0)
            log_line("config: %s line %d not understood, ignored", path, number);
    fclose(file);
}

static void config_log(const c2p_config *config)
{
    log_line("config: %s mode", config->custom_mode ? "custom" : "default");
    log_line("config: release=%u min_hold=%u max_hold=%u forward_intercepted=%d "
             "dismiss_prompt=%d trust_pad_check=%d",
             config->release_ms, config->min_hold_ms, config->max_hold_ms,
             config->forward_intercepted, config->dismiss_prompt, config->trust_pad_check);
    char long_ok[128];
    log_line("config: first_repeat=%u repeat=%u long_ok=%s after %u ms", config->first_repeat_ms,
             config->repeat_ms,
             c2p_buttons_text(config->long_ok, long_ok, sizeof(long_ok)), config->long_ok_ms);
    for (int key = 1; key < C2P_KEYS; key++)
    {
        char named[128];
        char from[32];
        if (config->code_to_button[key] != 0)
            log_line("config: key %d (%s) -> %s", key, c2p_key_text(key, from, sizeof(from)),
                     c2p_buttons_text(config->code_to_button[key], named, sizeof(named)));
    }
}

/* Written beside the old file and moved over it, so a crash cannot leave half. */
static bool custom_save(const c2p_config *custom)
{
    FILE *const file = fopen(CUSTOM_PATH ".new", "w");
    if (file == NULL)
        return false;
    const bool written = c2p_config_write_map(custom, file);
    return fclose(file) == 0 && written && rename(CUSTOM_PATH ".new", CUSTOM_PATH) == 0;
}

static void serve_panel(bridge *self)
{
    web_poll(&self->panel, now_ms());
    if (self->panel.changed)
    {
        self->panel.changed = false;
        c2p_reset(&self->state);
        config_log(panel_config(&self->panel));
    }
    if (self->panel.save)
    {
        self->panel.save = false;
        const bool saved = custom_save(&self->custom);
        log_line("config: %s %s", CUSTOM_PATH, saved ? "saved" : "NOT saved");
        if (!saved)
            panel_save_failed(&self->panel);
    }
    if (self->panel.stop)
    {
        log_line("stop: asked by the web panel");
        stop_now();
    }
}

/* The last line of a notification: where the panel is. */
static const char *panel_line(void)
{
    static char text[64];
    const char *const address = web_address();
    snprintf(text, sizeof(text), "%s%s", address[0] != '\0' ? "\nSettings: " : "", address);
    return text;
}

static void on_event(const ctl_event *event, void *context)
{
    if (event->type == CTL_ADDED)
        ((bridge *)context)->last_added_ms = now_ms();
}

static outcome wait_clear(bridge *self)
{
    log_line("wait: looking for real controllers");
    self->panel.status = "waiting";
    user_pads users;
    user_pads_init(&users);
    const uint64_t start = now_ms();
    uint64_t next_check = start;
    uint64_t clear_since = 0;
    bool told = false;
    bool told_unknown = false;
    outcome result = OUT_ERROR;
    for (;;)
    {
        if (stop_requested())
        {
            result = OUT_STOP;
            break;
        }
        if (!klog_reader_poll(&self->klog, &self->tracker, on_event, self))
            break;
        serve_panel(self);
        /* A key can be learned while the DualSense is on. Nothing is forwarded here. */
        int key = 0;
        if (self->panel.listen != 0)
        {
            pad_raw raw;
            const bool read = pad_port_read(&self->remote, &raw);
            const c2p_remote_sample sample = remote_sample(read, &raw);
            key = c2p_sample_key(panel_config(&self->panel), &sample);
        }
        (void)panel_input(&self->panel, key, now_ms());
        const uint64_t now = now_ms();
        if (now >= next_check)
        {
            next_check = now + 500;
            pad_presence presence = user_pads_check(&users);
            /* The pad service gave no answer: the log's own table may. */
            const bool from_log = presence == PRESENCE_UNKNOWN && self->tracker.tables > 0;
            if (from_log)
                presence = self->tracker.other_count > 0 ? PRESENCE_CONNECTED : PRESENCE_NONE;

            if (presence != PRESENCE_NONE)
                clear_since = 0;
            else if (clear_since == 0)
                clear_since = now;
            /* probe-001.log (14.40): scePadOpen(user, 0, 0) from a payload always
             * failed, so the pad service said UNKNOWN even with the controller on
             * and off. Staying UNKNOWN is therefore normal and must not stop the
             * bridge: it waits (injecting nothing) until the kernel log settles it. */
            if (presence == PRESENCE_UNKNOWN && !told_unknown)
            {
                told_unknown = true;
                log_line("wait: cannot tell yet whether a controller is connected; "
                         "waiting, nothing is injected");
                notify("cec2pad: turn the DualSense OFF now.\n"
                       "Already off? Turn it on, then off again.%s", panel_line());
            }

            if (presence == PRESENCE_CONNECTED && !told)
            {
                log_line("wait: a controller is connected, nothing is injected");
                notify("cec2pad: a controller is connected.\nTurn it off to use the TV remote.%s",
                       panel_line());
                told = true;
            }
            /* A device that was only just added may not have reached the pad service. */
            if (clear_since != 0 && now - clear_since >= CLEAR_MS &&
                now - self->last_added_ms >= CLEAR_MS)
            {
                log_line("wait: no controller, by %s (klog others=%d)",
                         from_log ? "the kernel log" : "the pad service",
                         self->tracker.other_count);
                ctl_forget_others(&self->tracker);
                result = OUT_CLEAR;
                break;
            }
        }
        usleep(20000);
    }
    user_pads_close(&users);
    return result;
}

static void log_input(const pad_raw *raw, uint32_t held)
{
    const uint8_t code = ((const uint8_t *)&raw->data)[PAD_REMOTE_CODE_OFFSET];
    char named[128];
    log_line("input: buttons=0x%08x code=%u (%s) connected=%u, pad holds %s", raw->data.buttons,
             code, c2p_code_name(code), raw->data.connected,
             c2p_buttons_text(held, named, sizeof(named)));
}

static outcome run_active(bridge *self, unsigned tables_before)
{
    enum
    {
        PHASE_TABLE,  /* neutral until the log's controller table shows we are alone */
        PHASE_PROMPT, /* neutral, then Circle, then neutral */
        PHASE_RUN
    } phase = PHASE_TABLE;
    const uint64_t start = now_ms();
    uint64_t prompt_at = 0;
    uint64_t next_user = start + 1000;
    uint64_t inserted_at = 0;
    uint32_t held = 0;
    uint32_t last_buttons = 0;
    uint8_t last_code = 0;
    bool last_read = false;
    int failures = 0;
    self->panel.status = "starting";

    for (;; usleep(TICK_US))
    {
        serve_panel(self);
        /* Every reason to stop comes before anything is inserted. */
        if (stop_requested())
            return OUT_STOP;
        if (!klog_reader_poll(&self->klog, &self->tracker, on_event, self))
        {
            log_line("active: lost the kernel log, so a controller could go unseen");
            return OUT_ERROR;
        }
        if (self->tracker.other_count > 0)
        {
            log_line("active: another device 0x%llx connected",
                     (unsigned long long)self->tracker.others[0]);
            return OUT_CONTROLLER;
        }
        if (self->tracker.own_removed)
        {
            log_line("active: the system removed the virtual pad");
            return OUT_AGAIN;
        }
        const uint64_t now = now_ms();
        if (now >= next_user)
        {
            next_user = now + 1000;
            int user = -1;
            if (sceUserServiceGetForegroundUser(&user) == 0 && user != self->pad.user_id)
            {
                log_line("active: the foreground user is now 0x%08x", (uint32_t)user);
                return OUT_AGAIN;
            }
        }

        uint32_t want = 0;
        if (phase == PHASE_TABLE)
        {
            const bool confirmed = self->tracker.tables > tables_before;
            if (!confirmed && now - start >= TABLE_WAIT_MS && !self->base.trust_pad_check)
            {
                log_line("active: klog showed no controller table, so being alone is not "
                         "confirmed, stopping (see trust_pad_check in docs/TESTING.md)");
                return OUT_ERROR;
            }
            if (confirmed || now - start >= TABLE_WAIT_MS)
            {
                log_line("active: no other controller, by %s",
                         confirmed ? "the kernel log's table" : "trust_pad_check");
                phase = PHASE_PROMPT;
                prompt_at = start + PROMPT_AT_MS > now ? start + PROMPT_AT_MS : now;
                if (self->base.dismiss_prompt)
                    log_line("active: closing the console's prompt with Circle");
            }
        }
        else if (phase == PHASE_PROMPT)
        {
            if (self->base.dismiss_prompt && now >= prompt_at && now < prompt_at + PROMPT_HOLD_MS)
                want = C2P_BTN_CIRCLE;
            if (!self->base.dismiss_prompt || now >= prompt_at + PROMPT_HOLD_MS + SETTLE_MS)
            {
                phase = PHASE_RUN;
                c2p_reset(&self->state);
                log_line("active: forwarding the remote");
                self->panel.status = "ready";
                notify("cec2pad " C2P_VERSION " READY. Leave the DualSense OFF.\n"
                       "Use the TV REMOTE in your app.%s", panel_line());
            }
        }
        else
        {
            pad_raw raw;
            const bool read = pad_port_read(&self->remote, &raw);
            c2p_remote_sample sample = remote_sample(read, &raw);
            sample.system_front = self->base.quiet_in_menus && front_is_system(now);
            const c2p_config *const config = panel_config(&self->panel);
            if (panel_input(&self->panel, c2p_sample_key(config, &sample), now))
                c2p_reset(&self->state); /* the panel is learning this key */
            else
                want = c2p_update(&self->state, config, &sample, now);
            const uint8_t code =
                read ? ((const uint8_t *)&raw.data)[PAD_REMOTE_CODE_OFFSET] : 0;
            const uint32_t buttons = read ? raw.data.buttons : 0;
            if (read && (!last_read || buttons != last_buttons || code != last_code))
                log_input(&raw, want);
            last_read = read;
            last_buttons = buttons;
            last_code = code;
        }

        if (want == held && now - inserted_at < INSERT_MS)
            continue;
        if (want != held)
        {
            char named[128];
            log_line("pad: %s", c2p_buttons_text(want, named, sizeof(named)));
        }
        inserted_at = now;
        held = want;
        failures = vpad_insert(&self->pad, want) == 0 ? 0 : failures + 1;
        if (failures >= INSERT_FAILURES)
        {
            log_line("active: the virtual pad stopped accepting input");
            return OUT_ERROR;
        }
    }
}

static outcome run(bridge *self)
{
    int short_runs = 0;
    for (;;)
    {
        outcome result = wait_clear(self);
        if (result != OUT_CLEAR)
            return result;

        const unsigned tables = self->tracker.tables;
        const uint64_t start = now_ms();
        if (vpad_create(&self->pad, &self->klog, &self->tracker))
            result = run_active(self, tables);
        else
            result = self->tracker.other_count > 0 ? OUT_CONTROLLER : OUT_ERROR;
        vpad_remove(&self->pad, &self->tracker);
        c2p_reset(&self->state);
        if (result == OUT_STOP || result == OUT_ERROR)
            return result;

        short_runs = now_ms() - start < SHORT_RUN_MS ? short_runs + 1 : 0;
        if (short_runs >= SHORT_RUNS)
        {
            log_line("bridge: the virtual pad keeps going away, stopping");
            return OUT_ERROR;
        }
    }
}

int main(void)
{
    static bridge self;
    const uint64_t started = now_ms();
    const char *const path = log_open("bridge");
    process_name("cec2pad.elf");
    log_line("bridge: ps5-cec2pad %s, log %s", C2P_VERSION,
             path[0] != '\0' ? path : "(klog only)");
    if (!instance_lock())
    {
        notify("cec2pad: not started, it is already running or cannot lock.");
        log_close();
        return 1;
    }
    stop_setup();
    c2p_config_defaults(&self.base);
    config_read(&self.base, CONFIG_PATH);
    self.custom = self.base;
    config_read(&self.custom, CUSTOM_PATH);
    self.base.custom_mode = false;
    panel_init(&self.panel, &self.base, &self.custom);
    config_log(panel_config(&self.panel));
    ctl_init(&self.tracker);
    c2p_reset(&self.state);
    remote_init(&self.remote);
    self.klog.file = -1;
    self.pad.handle = -1;

    outcome result = OUT_ERROR;
    if (platform_init())
    {
        /* The virtual pad's id, and news of real controllers, come only from here. */
        if (klog_reader_open(&self.klog) && klog_reader_drain(&self.klog, &self.tracker))
        {
            web_open(self.base.web ? self.base.web_port : 0);
            if (self.base.quiet_in_menus)
                front_open();
            result = run(&self);
            front_close();
            web_close();
        }
        else
            log_line("bridge: no kernel log, stopping");
    }

    pad_port_close(&self.remote);
    klog_reader_close(&self.klog);
    struct rusage usage;
    memset(&usage, 0, sizeof(usage));
    const int asked = getrusage(RUSAGE_SELF, &usage);
    log_line("usage: getrusage = %d, peak memory %ld KB, processor %ld ms in %llu s", asked,
             usage.ru_maxrss,
             (long)(usage.ru_utime.tv_sec + usage.ru_stime.tv_sec) * 1000 +
                 (long)(usage.ru_utime.tv_usec + usage.ru_stime.tv_usec) / 1000,
             (unsigned long long)((now_ms() - started) / 1000));
    log_line("bridge: %s", result == OUT_STOP ? "stopped on request" : "stopped on an error");
    if (result == OUT_STOP)
        notify("cec2pad: stopped.");
    else
        notify("cec2pad: stopped on an error.\n%s", path);
    usleep(500000);
    log_close();
    return result == OUT_STOP ? 0 : 1;
}
