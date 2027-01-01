/*
 * ps5-cec2pad - host tests for src/common/controllers.c.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Lines written after the formats quoted in controllers.h, and lines captured on
 * firmware 14.40 where marked.
 */
#include "../src/common/controllers.h"

#include "check.h"

#define OURS UINT64_C(0x100000002)
#define REAL UINT64_C(0x5030d)

static const char added_ours[] =
    "<118>#LOGIN MGR# Receive Event : SCE_MBUS_EVENT_DEVICE_ADDED "
    "[DeviceId:0x0000000100000002][type:1][subType:22][capabilityBattery:0]";
static const char added_real[] = "<118>#LOGIN MGR# Receive Event : SCE_MBUS_EVENT_DEVICE_ADDED "
                                 "[DeviceId:0x5030d][type:1][subType:0]";
static const char removed_real[] =
    "<118>#LOGIN MGR# Receive Event : SCE_MBUS_EVENT_DEVICE_REMOVED [DeviceId:0x5030d][type:1]";
static const char removed_ours[] =
    "SCE_MBUS_EVENT_DEVICE_REMOVED [DeviceId:0x0000000100000002][type:1][subType:22]";
static const char header[] = "<118>[CIM]  Pad";
static const char row_ours[] = "<118>[CIM] [0] 0x0000000100000002 0x1a1b33b9 1 22";
static const char row_real[] = "<118>[CIM] [1] 0x000000000005030d 0x1a1b33b9 1 0";
static const char row_empty[] = "<118>[CIM] [2] 0xffffffffffffffff 0xffffffff 0 0";
/* Lines captured verbatim in findings/cec2pad/probe-001.log (firmware 14.40). */
static const char umm_added[] = "<118>[Umm] processMbusEvent() event=DEVICE_ADDED "
                                "deviceId=0xb0300 deviceType=22 userId=0x0(0)";
static const char umm_removed[] = "<118>[Umm] processMbusEvent() event=DEVICE_REMOVED "
                                  "deviceId=0x90300 deviceType=22 userId=0x14640853(342100051)";
static const char umm_owner[] = "<118>[Umm] processMbusEvent() event=DEVICE_OWNER_CHANGED "
                                "deviceId=0xb0300 deviceType=22 userId=0x14640853(342100051)";
static const char login_removed_1440[] = "<118>#LOGIN MGR# Receive Event : "
                                         "SCE_MBUS_EVENT_DEVICE_REMOVED [DeviceId:0x90300][SubType:22][REASON:0]";
static const char cim_header_1440[] = "<118>[CIM]  Pad    deviceId        userId    main  sub    "
                                      "padHandle  vpadDeviceId isCoPilot";
static const char cim_row_b0300[] = "<118>[CIM] [0] 0x00000000000b0300 0x14640853   1   22  "
                                    "55378432    0x00000000    0";
static const char cim_empty_1440[] = "<118>[CIM] [0] 0xffffffffffffffff 0xffffffff  -1   -1        "
                                     "-1    0x00000000    0";
static const char cim_owner_banner[] = "<118>[CIM] [OWNER CHANGED][0x00000000000b0300][1][22][149547758100693]";
static const char cim_removed_banner[] = "<118>[CIM] [DEVICE REMOVED][0x0000000000090300][1][22][149547758100693]";

static void test_parse(void)
{
    ctl_event event = ctl_parse(added_ours);
    CHECK(event.type == CTL_ADDED && event.device_id == OURS && event.subtype == 22);
    event = ctl_parse("processMbusEvent() event=DEVICE_ADDED deviceId=0x1234 deviceType=22 x:0");
    CHECK(event.type == CTL_ADDED && event.device_id == 0x1234 && event.subtype == 22);
    event = ctl_parse("event=DEVICE_ADDED deviceId=0x1234");
    CHECK(event.type == CTL_ADDED && event.subtype == -1);
    CHECK(ctl_parse(removed_real).type == CTL_REMOVED);
    CHECK(ctl_parse(header).type == CTL_TABLE_HEADER);
    event = ctl_parse(row_real);
    CHECK(event.type == CTL_TABLE_ROW && event.device_id == REAL);
    CHECK(ctl_parse("[CIM] something else").type == CTL_NONE);
    CHECK(ctl_parse("[CIM] [").type == CTL_NONE);
    CHECK(ctl_parse("").type == CTL_NONE);
    /* The 14.40 forms in probe-001.log. */
    event = ctl_parse(umm_added);
    CHECK(event.type == CTL_ADDED && event.device_id == 0xb0300 && event.subtype == 22);
    event = ctl_parse(umm_removed);
    CHECK(event.type == CTL_REMOVED && event.device_id == 0x90300 && event.subtype == 22);
    event = ctl_parse(login_removed_1440);
    CHECK(event.type == CTL_REMOVED && event.device_id == 0x90300);
    CHECK(ctl_parse(umm_owner).type == CTL_NONE);
    CHECK(ctl_parse(cim_header_1440).type == CTL_TABLE_HEADER);
    event = ctl_parse(cim_row_b0300);
    CHECK(event.type == CTL_TABLE_ROW && event.device_id == 0xb0300);
    event = ctl_parse(cim_empty_1440);
    CHECK(event.type == CTL_TABLE_ROW && event.device_id == UINT64_C(0xffffffffffffffff));
    CHECK(ctl_parse(cim_owner_banner).type == CTL_NONE);
    CHECK(ctl_parse(cim_removed_banner).type == CTL_NONE);
    /* Our own log must not come back as an event. */
    CHECK(ctl_parse("<118>[cec2pad.elf] cec2pad: vpad: no DEVICE_ADDED line [DeviceId:0x1]").type ==
          CTL_NONE);
}

static void test_events(void)
{
    ctl_tracker tracker;
    ctl_init(&tracker);
    ctl_feed(&tracker, added_real);
    ctl_feed(&tracker, added_real);
    CHECK(tracker.other_count == 1 && tracker.others[0] == REAL);
    ctl_feed(&tracker, removed_real);
    CHECK(tracker.other_count == 0);

    /* Until it is named, our own pad is a stranger too. */
    ctl_feed(&tracker, added_ours);
    CHECK(tracker.other_count == 1);
    ctl_set_own(&tracker, OURS);
    CHECK(tracker.other_count == 0);
    ctl_feed(&tracker, added_ours);
    CHECK(tracker.other_count == 0);
    CHECK(!tracker.own_removed);
    ctl_feed(&tracker, added_real);
    CHECK(tracker.other_count == 1);
    ctl_feed(&tracker, removed_ours);
    CHECK(tracker.own_removed);
}

static void test_table(void)
{
    ctl_tracker tracker;
    ctl_init(&tracker);
    ctl_set_own(&tracker, OURS);
    ctl_feed(&tracker, header);
    ctl_feed(&tracker, row_ours);
    ctl_feed(&tracker, "another process says something");
    ctl_feed(&tracker, row_real);
    CHECK(tracker.other_count == 1); /* at once, before the table ends */
    CHECK(tracker.tables == 0);
    ctl_feed(&tracker, row_empty);
    ctl_quiet(&tracker);
    CHECK(tracker.tables == 1 && tracker.other_count == 1 && tracker.others[0] == REAL);

    /* The next table no longer has it. */
    ctl_feed(&tracker, header);
    ctl_feed(&tracker, row_ours);
    ctl_feed(&tracker, row_empty);
    CHECK(tracker.other_count == 1);
    ctl_quiet(&tracker);
    CHECK(tracker.tables == 2 && tracker.other_count == 0);

    /* A header alone clears nothing and confirms nothing. */
    ctl_feed(&tracker, added_real);
    ctl_feed(&tracker, header);
    ctl_quiet(&tracker);
    CHECK(tracker.tables == 2 && tracker.other_count == 1);
    ctl_forget_others(&tracker);
    CHECK(tracker.other_count == 0);
}

static void test_probe001_sequence(void)
{
    /* The controller turned off, then on again: exactly probe-001.log's lines. */
    ctl_tracker tracker;
    ctl_init(&tracker);
    ctl_feed(&tracker, umm_removed);
    ctl_feed(&tracker, cim_removed_banner);
    ctl_feed(&tracker, cim_header_1440);
    for (int row = 0; row < 4; row++)
        ctl_feed(&tracker, cim_empty_1440);
    ctl_feed(&tracker, login_removed_1440);
    ctl_quiet(&tracker);
    CHECK(tracker.tables == 1 && tracker.other_count == 0);

    ctl_feed(&tracker, umm_added);
    CHECK(tracker.other_count == 1);
    ctl_feed(&tracker, cim_owner_banner);
    ctl_feed(&tracker, cim_header_1440);
    ctl_feed(&tracker, cim_row_b0300);
    ctl_feed(&tracker, cim_empty_1440);
    ctl_quiet(&tracker);
    CHECK(tracker.tables == 2 && tracker.other_count == 1);
}

/* bridge-001.log (14.40), from 100.688 s: the DualSense comes back while the virtual
 * pad exists. The table printed when the pad goes does not list the DualSense. */
static void test_reconnect(void)
{
    ctl_tracker tracker;
    ctl_init(&tracker);
    ctl_set_own(&tracker, 0x1c030d);
    ctl_feed(&tracker, "<118>#LOGIN MGR# Receive Event : SCE_MBUS_EVENT_DEVICE_ADDED "
                       "[DeviceId:0x1d0300][type:1][subType:22][capabilityBattery:1]");
    ctl_feed(&tracker, "<118>[Umm] processMbusEvent() event=DEVICE_ADDED deviceId=0x1d0300 "
                       "deviceType=22 userId=0x0(0)");
    CHECK(tracker.other_count == 1);
    ctl_set_own(&tracker, 0);
    ctl_feed(&tracker, "<118>[Umm] processMbusEvent() event=DEVICE_REMOVED deviceId=0x1c030d "
                       "deviceType=22 userId=0x14640853(342100051)");
    ctl_feed(&tracker, cim_header_1440);
    for (int row = 0; row < 4; row++)
        ctl_feed(&tracker, cim_empty_1440);
    ctl_quiet(&tracker);
    CHECK(tracker.tables == 1);
    CHECK(tracker.other_count == 1 && tracker.others[0] == 0x1d0300);

    /* Turned off before it got a user: gone. */
    const ctl_tracker waiting = tracker;
    ctl_feed(&tracker, "event=DEVICE_REMOVED deviceId=0x1d0300 deviceType=22");
    CHECK(tracker.other_count == 0);
    ctl_feed(&tracker, cim_header_1440);
    ctl_feed(&tracker, cim_empty_1440);
    ctl_quiet(&tracker);
    CHECK(tracker.other_count == 0);

    /* Once a table has listed it, a later table without it clears it. */
    tracker = waiting;
    ctl_feed(&tracker, cim_header_1440);
    ctl_feed(&tracker, "<118>[CIM] [0] 0x00000000001d0300 0x14640853   1   22  1    0x00000000    0");
    ctl_quiet(&tracker);
    CHECK(tracker.other_count == 1);
    ctl_feed(&tracker, cim_header_1440);
    ctl_feed(&tracker, cim_empty_1440);
    ctl_quiet(&tracker);
    CHECK(tracker.other_count == 0);
}

/* The console was turned on with the TV remote: the log is silent until our own pad
 * is added, and the table that follows settles it. */
static void test_silent_start(void)
{
    ctl_tracker tracker;
    ctl_init(&tracker);
    CHECK(ctl_others(&tracker) == CTL_UNKNOWN);
    ctl_feed(&tracker, added_ours);
    ctl_set_own(&tracker, OURS);
    CHECK(ctl_others(&tracker) == CTL_UNKNOWN);
    const ctl_tracker added = tracker;

    ctl_feed(&tracker, cim_header_1440);
    ctl_feed(&tracker, row_ours);
    ctl_feed(&tracker, cim_empty_1440);
    ctl_quiet(&tracker);
    CHECK(ctl_others(&tracker) == CTL_ALONE);

    /* A DualSense that was on all along shows up in the same table. */
    tracker = added;
    ctl_feed(&tracker, cim_header_1440);
    ctl_feed(&tracker, row_ours);
    ctl_feed(&tracker, cim_row_b0300);
    CHECK(ctl_others(&tracker) == CTL_CONNECTED);
    ctl_quiet(&tracker);
    CHECK(ctl_others(&tracker) == CTL_CONNECTED);

    /* Added, with no table yet: connected, not unknown. */
    ctl_init(&tracker);
    ctl_feed(&tracker, umm_added);
    CHECK(ctl_others(&tracker) == CTL_CONNECTED);
}

static void test_many(void)
{
    ctl_tracker tracker;
    ctl_init(&tracker);
    for (unsigned id = 1; id <= 100; id++)
    {
        char line[96];
        snprintf(line, sizeof(line), "DEVICE_ADDED [DeviceId:0x%x][subType:0]", id);
        ctl_feed(&tracker, line);
    }
    CHECK(tracker.other_count == CTL_MAX);
}

int main(void)
{
    test_parse();
    test_events();
    test_table();
    test_probe001_sequence();
    test_reconnect();
    test_silent_start();
    test_many();
    return check_report("controllers");
}
