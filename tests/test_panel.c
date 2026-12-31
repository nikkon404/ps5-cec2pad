/*
 * ps5-cec2pad - host tests for src/panel.c.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <string.h>

#include "../src/panel.h"
#include "check.h"

static c2p_config base;
static c2p_config custom;
static panel self;
static char text[PANEL_TEXT];
static uint64_t now;

static void start(void)
{
    c2p_config_defaults(&base);
    custom = base;
    panel_init(&self, &base, &custom);
    now = 1000;
}

static int ask(const char *method, const char *target, const char *headers)
{
    char request[512];
    snprintf(request, sizeof(request), "%s %s HTTP/1.1\r\n%s\r\n", method, target, headers);
    memset(text, 0, sizeof(text));
    return panel_request(&self, request, now, text).status;
}

static int post(const char *target)
{
    return ask("POST", target, "Host: 192.168.1.5:8420\r\nx-cec2pad: 1\r\n");
}

static bool shows(const char *part)
{
    return ask("GET", "/api/state", "Host: 192.168.1.5:8420\r\n") == 200 &&
           strstr(text, part) != NULL;
}

static bool input(int key, uint64_t step)
{
    now += step;
    return panel_input(&self, key, now);
}

static void test_learn(void)
{
    start();
    CHECK(post("/api/listen?v=l1") == 409); /* default mode is fixed */
    CHECK(self.listen == 0);
    CHECK(post("/api/mode?v=custom") == 200);
    CHECK(panel_config(&self) == &custom && self.changed && self.save);
    CHECK(shows("\"cross\":\"ok\"") && shows("\"up\":\"up arrow\""));
    CHECK(shows("\"square\":\"\""));
    self.changed = self.save = false;

    CHECK(post("/api/listen?v=l1") == 200);
    CHECK(shows("\"listen\":\"l1\",\"left\":10000"));
    /* A key that was already down does not count until it was let go. */
    CHECK(input(23, 8));
    CHECK(self.listen != 0);
    CHECK(input(0, 8));
    CHECK(input(23, 8));
    CHECK(self.listen == 0 && self.changed && self.save);
    CHECK(custom.code_to_button[23] == C2P_BTN_L1);
    CHECK(base.code_to_button[23] == 0);
    CHECK(shows("Saved: rewind is now l1.") && shows("\"l1\":\"rewind\""));
    /* The learned key is not forwarded, even when it repeats. */
    CHECK(input(0, 200));
    CHECK(input(23, 90));
    CHECK(input(0, 299));
    CHECK(!input(0, 10));

    /* Another key for L1 takes the place of the first. */
    CHECK(post("/api/listen?v=l1") == 200);
    input(0, 8);
    input(C2P_KEY_UP, 8);
    CHECK(custom.code_to_button[C2P_KEY_UP] == C2P_BTN_L1 && custom.code_to_button[23] == 0);
    CHECK(shows("up arrow is now l1 (it was up)") && shows("\"up\":\"\""));
}

static void test_no_input(void)
{
    start();
    post("/api/mode?v=custom");
    self.changed = self.save = false;
    CHECK(post("/api/listen?v=square") == 200);
    CHECK(input(0, 9999));
    CHECK(self.listen != 0);
    CHECK(!input(0, 1) || self.listen == 0);
    CHECK(self.listen == 0 && !self.changed && !self.save);
    CHECK(shows("No input was given"));
    CHECK(!input(0, 8));

    CHECK(post("/api/listen?v=square") == 200);
    CHECK(post("/api/cancel") == 200);
    CHECK(self.listen == 0 && shows("Cancelled"));
}

static void test_other_requests(void)
{
    start();
    post("/api/mode?v=custom");
    CHECK(post("/api/clear?v=cross") == 200 && custom.code_to_button[C2P_CODE_OK] == 0);
    CHECK(post("/api/long?v=0") == 200 && custom.long_ok == 0);
    CHECK(post("/api/reset") == 200);
    CHECK(custom.code_to_button[C2P_CODE_OK] == C2P_BTN_CROSS && custom.long_ok == C2P_BTN_PS);
    CHECK(custom.custom_mode);
    post("/api/clear?v=cross");
    CHECK(post("/api/mode?v=default") == 200 && panel_config(&self) == &base);
    CHECK(shows("\"cross\":\"ok\""));
    CHECK(post("/api/mode?v=custom") == 200 && shows("\"cross\":\"\""));
    CHECK(post("/api/listen?v=nothing") == 400);
    CHECK(post("/api/listen") == 400);
    CHECK(post("/api/mode?v=x") == 400);
    CHECK(post("/api/none") == 404);
    CHECK(!self.stop);
    CHECK(post("/api/stop") == 200 && self.stop);
}

static void test_refusals(void)
{
    start();
    CHECK(ask("GET", "/", "Host: 192.168.1.5:8420\r\n") == 200);
    CHECK(ask("GET", "/", "Host: evil.example\r\n") == 403);
    CHECK(ask("GET", "/", "") == 403);
    CHECK(ask("POST", "/api/stop", "Host: 192.168.1.5:8420\r\n") == 403);
    CHECK(ask("OPTIONS", "/api/stop", "Host: 192.168.1.5:8420\r\n") == 405);
    CHECK(ask("GET", "/api/stop", "Host: 192.168.1.5:8420\r\n") == 404);
    CHECK(!self.stop);
    CHECK(panel_request(&self, "", now, text).status == 400);
    CHECK(panel_request(&self, "GET", now, text).status == 400);
}

static void test_too_many(void)
{
    start();
    custom.custom_mode = true;
    for (int key = 1; key < C2P_KEYS; key++)
        custom.code_to_button[key] = C2P_BTN_TOUCHPAD;
    const int status = ask("GET", "/api/state", "Host: 1.2.3.4\r\n");
    CHECK(status == 200 || status == 500);
}

static void test_saved_map(void)
{
    start();
    custom.custom_mode = true;
    custom.code_to_button[C2P_CODE_OK] = 0;
    custom.code_to_button[99] = C2P_BTN_R2;
    custom.code_to_button[C2P_KEY_BIT + 25] = C2P_BTN_L2;
    custom.code_to_button[C2P_KEY_BIT + 15] = 0;
    custom.code_to_button[C2P_KEY_LEFT] = C2P_BTN_SQUARE;
    custom.long_ok = 0;
    FILE *const file = tmpfile();
    CHECK(file != NULL);
    if (file == NULL)
        return;
    CHECK(c2p_config_write_map(&custom, file));
    rewind(file);
    c2p_config loaded;
    c2p_config_defaults(&loaded);
    loaded.code_to_button[26] = C2P_BTN_L3; /* from cec2pad.conf, removed in the panel */
    char line[160];
    while (fgets(line, sizeof(line), file) != NULL)
        CHECK(c2p_config_line(&loaded, line) == 0);
    fclose(file);
    CHECK(memcmp(loaded.code_to_button, custom.code_to_button, sizeof(custom.code_to_button)) == 0);
    CHECK(loaded.custom_mode && loaded.long_ok == 0);
}

int main(void)
{
    test_learn();
    test_no_input();
    test_other_requests();
    test_refusals();
    test_too_many();
    test_saved_map();
    return check_report("panel");
}
