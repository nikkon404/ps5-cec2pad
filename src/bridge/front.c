/*
 * ps5-cec2pad - is the console's own interface in front (home screen or PS menu)?
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The two event flags, their calls and the overlay bit follow ItsBlurf/PoorDS4
 * payload/game_pad_bridge_main.c (open_system_state_monitor, poll_app_focus,
 * update_game_focus) and payload/game_input_focus.h, GPL-3.0-or-later. PoorDS4
 * credits drakmor/ShadowMountPlus for them. Seen working there on 11.60;
 * UNVERIFIED on 14.40.
 *
 * PoorDS4 knows its game's app id and compares with that. Here any app will do, so
 * the focused id is looked up instead: SceShellUI is taken to be the home screen
 * (UNVERIFIED; the log names every owner).
 */
#include "front.h"

#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/sysctl.h>
#include <sys/user.h>

#include "../common/log.h"

#define WAITMODE_OR 2u
#define OVERLAY_BIT UINT64_C(0x04000000)
#define NO_BITS_SET 0x80020010u
#define LOOKUP_RETRY_MS 1000
#define LOOKUP_TRIES 5

int sceKernelOpenEventFlag(intptr_t *flag, const char *name);
int sceKernelPollEventFlag(intptr_t flag, uint64_t bits, unsigned int mode, uint64_t *pattern);
int sceKernelCloseEventFlag(intptr_t flag);

/* ps5-payload-dev/sdk samples/ps/main.c, which also lists processes as below. */
typedef struct app_info
{
    uint32_t app_id;
    uint64_t unknown1;
    char title_id[14];
    char unknown2[0x3c];
} app_info_t;
int sceKernelGetAppInfo(pid_t pid, app_info_t *info);

typedef struct flag
{
    const char *name;
    intptr_t handle;
    bool open;
    int last;
} flag;

static flag g_focus = {.name = "SceShellCoreUtilAppFocus"};
static flag g_overlay = {.name = "SceShellCoreUtilPowerControl"};

static bool g_focus_known;
static uint64_t g_focus_id;
static bool g_home;
static bool g_menu;
static int g_tries; /* lookups left for this id */
static uint64_t g_retry_at;
static bool g_system;

static void open_flag(flag *self)
{
    self->handle = -1;
    self->last = 0;
    const int result = sceKernelOpenEventFlag(&self->handle, self->name);
    self->open = result == 0;
    log_line("front: sceKernelOpenEventFlag(%s) = 0x%08x", self->name, (uint32_t)result);
}

/* Reads without clearing. False: nothing was learned. */
static bool poll_flag(flag *self, uint64_t *pattern)
{
    if (!self->open)
        return false;
    *pattern = 0;
    const int result = sceKernelPollEventFlag(self->handle, UINT64_MAX, WAITMODE_OR, pattern);
    if (result != self->last)
        log_line("front: sceKernelPollEventFlag(%s) = 0x%08x", self->name, (uint32_t)result);
    self->last = result;
    if ((uint32_t)result == NO_BITS_SET)
        *pattern = 0;
    return result == 0 || (uint32_t)result == NO_BITS_SET;
}

/* Name the processes of an app. True when one was found; *shell when it is ShellUI. */
static bool find_owner(uint32_t app_id, bool *shell)
{
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0};
    size_t length = 0;
    *shell = false;
    if (sysctl(mib, 4, NULL, &length, NULL, 0) != 0)
        return false;
    length += 16 * sizeof(struct kinfo_proc); /* some may start in between */
    char *const list = malloc(length);
    if (list == NULL)
        return false;
    if (sysctl(mib, 4, list, &length, NULL, 0) != 0)
        length = 0;
    bool found = false;
    for (size_t at = 0; at + sizeof(struct kinfo_proc) <= length;)
    {
        struct kinfo_proc process;
        memcpy(&process, list + at, sizeof(process));
        if (process.ki_structsize <= 0)
            break;
        at += (size_t)process.ki_structsize;
        app_info_t info;
        memset(&info, 0, sizeof(info));
        if (sceKernelGetAppInfo(process.ki_pid, &info) != 0 || info.app_id != app_id)
            continue;
        found = true;
        process.ki_comm[sizeof(process.ki_comm) - 1] = '\0';
        info.title_id[sizeof(info.title_id) - 1] = '\0';
        log_line("front: app 0x%08x is %s (%s)", app_id, process.ki_comm, info.title_id);
        if (strcmp(process.ki_comm, "SceShellUI") == 0)
            *shell = true;
    }
    free(list);
    return found;
}

void front_open(void)
{
    open_flag(&g_focus);
    open_flag(&g_overlay);
}

bool front_is_system(uint64_t now)
{
    uint64_t pattern = 0;
    if (poll_flag(&g_overlay, &pattern))
        g_menu = (pattern & OVERLAY_BIT) != 0;

    if (poll_flag(&g_focus, &pattern))
    {
        if (!g_focus_known || pattern != g_focus_id)
        {
            log_line("front: focus 0x%016llx", (unsigned long long)pattern);
            g_focus_known = true;
            g_focus_id = pattern;
            g_home = false;
            g_tries = (uint32_t)pattern != 0 && (uint32_t)pattern != UINT32_MAX ? LOOKUP_TRIES : 0;
            g_retry_at = now;
        }
        if (g_tries > 0 && now >= g_retry_at)
        {
            g_tries--;
            g_retry_at = now + LOOKUP_RETRY_MS;
            if (find_owner((uint32_t)g_focus_id, &g_home))
                g_tries = 0;
            else if (g_tries == 0)
                log_line("front: no process has app id 0x%08x", (uint32_t)g_focus_id);
        }
    }

    const bool system = g_home || g_menu;
    if (system != g_system)
        log_line("front: %s (home=%d menu=%d)",
                 system ? "the console has the remote" : "an app has the remote", g_home, g_menu);
    g_system = system;
    return system;
}

void front_close(void)
{
    if (g_focus.open)
        log_line("front: close = 0x%08x", (uint32_t)sceKernelCloseEventFlag(g_focus.handle));
    if (g_overlay.open)
        log_line("front: close = 0x%08x", (uint32_t)sceKernelCloseEventFlag(g_overlay.handle));
    g_focus.open = g_overlay.open = false;
}
