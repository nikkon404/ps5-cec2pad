/*
 * ps5-cec2pad - process start-up shared by the probe and the bridge.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * platform_init follows elevate() and pad_libraries() in griches/PS5_DevLoop
 * payload/main.c, Copyright (C) 2026 Gary Riches, GPL-3.0-or-later.
 */
#include "platform.h"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <ps5/kernel.h>

#include "log.h"
#include "pad_api.h"

#define LOCK_PATH C2P_DIR "/lock"
/* DevLoop: the credentials the pad service and libSceMbus accept from a payload. */
#define PAD_AUTHID 0x4800000000010003ull

static volatile sig_atomic_t g_stop;
static void *g_mbus;

/* As elfldr (socksrv.c, main) and pldmgr (src/main.c) name themselves. A payload sent
 * over a socket is otherwise called payload.elf. */
void process_name(const char *name)
{
    log_line("thr_set_name(%s) = %d", name, (int)syscall(SYS_thr_set_name, -1, name));
}

bool instance_lock(void)
{
    /* The kernel drops the lock with the process, so a crash leaves none behind.
     * The descriptor is kept open on purpose. */
    const int file = open(LOCK_PATH, O_RDWR | O_CREAT, 0666);
    if (file < 0)
    {
        log_line("lock: open %s: %s", LOCK_PATH, strerror(errno));
        return false;
    }
    if (flock(file, LOCK_EX | LOCK_NB) != 0)
    {
        log_line("lock: %s", errno == EWOULDBLOCK ? "another probe or bridge is running"
                                                  : strerror(errno));
        close(file);
        return false;
    }
    log_line("lock: taken");
    return true;
}

static void on_signal(int number)
{
    (void)number;
    g_stop = 1;
}

void stop_setup(void)
{
    struct sigaction action;
    memset(&action, 0, sizeof(action));
    action.sa_handler = on_signal;
    sigaction(SIGTERM, &action, NULL);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGHUP, &action, NULL);
    signal(SIGPIPE, SIG_IGN);
    if (unlink(C2P_STOP_FILE) == 0)
        log_line("stop: removed a leftover %s", C2P_STOP_FILE);
}

void stop_now(void)
{
    g_stop = 1;
}

bool stop_requested(void)
{
    static uint64_t next;
    const uint64_t now = now_ms();
    if (!g_stop && now >= next)
    {
        next = now + 250;
        if (access(C2P_STOP_FILE, F_OK) == 0)
        {
            log_line("stop: found %s", C2P_STOP_FILE);
            (void)unlink(C2P_STOP_FILE);
            g_stop = 1;
        }
    }
    return g_stop != 0;
}

bool platform_init(void)
{
    static const uint8_t all_caps[16] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
                                         0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
    const pid_t pid = getpid();
    log_line("system: firmware=0x%08x pid=%d uid=%d", kernel_get_fw_version(), (int)pid,
             (int)getuid());

    const int user_service = sceUserServiceInitialize(NULL);
    log_line("sceUserServiceInitialize = 0x%08x%s", (uint32_t)user_service,
             (uint32_t)user_service == USER_SERVICE_ALREADY_INITIALIZED ? " (already done)" : "");

    log_line("authid before = 0x%016llx", (unsigned long long)kernel_get_ucred_authid(pid));
    log_line("kernel_set_ucred_authid = %d", kernel_set_ucred_authid(pid, PAD_AUTHID));
    log_line("kernel_set_ucred_caps = %d", kernel_set_ucred_caps(pid, all_caps));

    /* DevLoop: libScePad's imports from libSceMbus are unresolved in a payload,
     * and a pad call before this load can end the process. */
    g_mbus = dlopen("/system/common/lib/libSceMbus.sprx", RTLD_NOW | RTLD_GLOBAL);
    if (g_mbus == NULL)
        g_mbus = dlopen("libSceMbus.sprx", RTLD_NOW | RTLD_GLOBAL);
    log_line("dlopen libSceMbus = %s", g_mbus != NULL ? "loaded" : "FAILED");
    if (g_mbus == NULL)
        return false;

    const int init = scePadInit();
    log_line("scePadInit = 0x%08x", (uint32_t)init);
    if (init != 0)
        return false;
    log_line("scePadSetProcessPrivilege(1) = 0x%08x", (uint32_t)scePadSetProcessPrivilege(1));
    return true;
}

void *platform_mbus(void)
{
    return g_mbus;
}
