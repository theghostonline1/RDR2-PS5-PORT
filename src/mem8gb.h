/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 theghostonline
 *
 * mem8gb.h: the experimental 8 GiB memory setting for the RDR2 port.
 *
 * The engine under neoenabler/ is NeoEnabler's (gasb07 and contributors, GPL-3.0-only, v0.9.0). Its headers are
 * unchanged except the 14.23 rows in its two tables and one more look at a page (PROVENANCE.md). This file is our glue: the launcher's
 * `mem8gb=` setting and the order in which NeoEnabler's manager calls its own engine (manager.c: memory_start,
 * memory_request, memory_data_tick, memory_shutdown). Every rule (when a write is allowed, the guards, the
 * rollback) stays in the vendored headers; nothing here re-implements one.
 *
 *   before the game is started (mem8gb=1 only; the default, mem8gb=0, never gets here):
 *     1. mem8gb_begin installs the mount hook into ShellCore (budget_mount_hook.h, bm_install), switches it on and asks it to
 *        report the next launch (memory_request(1)). The hook holds ShellCore's BeginAppMount2 call for an
 *        application mount ("mount hold") until the budget is chosen.
 *     2. Each second while the game starts (mem8gb_tick): memory_data_tick (budget_mount_control.h) reads the
 *        hook's mailbox. For RDR2's launch it takes ownership (bm_command(1)), waits for HELD (phase 2, gate 1,
 *        active > 0), checks the budget container is the one 8 GiB applies to (mbd_eligible) and runs the DATA
 *        transaction (mbd_apply). Then it answers the hook (bm_command(3)) and ShellCore goes on. Any other
 *        launch, or any check that says no, is released without a write (bm_command(2)).
 *     3. While the game runs: memory_data_tick checks the constructor's budget once (what the game took up).
 *   when the game has closed (mem8gb_finish): memory_data_tick restores the DATA extension (mbd_restore), clears
 *   the gate and the dirty flag (bm_field); then memory_shutdown (bm_remove) takes the hook out.
 *
 * Anything that goes wrong keeps upstream's safe side: memory_data_blocked holds the gate and no further write is
 * made; a failure to restore keeps the block until a reboot.
 *
 * Part of rdr2-60fps.c, which has logmsg. The console calls are the SDK's; the host test (test/core/test_mem8gb.c)
 * defines MEM8GB_SIM and mem8gb_sim.h puts a simulated kernel behind the same calls. */
#ifndef PORT_MEM8GB_H
#define PORT_MEM8GB_H

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#ifndef HOST_TEST
#include <pthread.h>
#endif

static void mem8gb_log_line(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void mem8gb_log_line(const char *fmt, ...) {
    char line[480];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    logmsg("8GB", "%s", line);
}

#include <sys/sysctl.h>
#include <sys/user.h>
#ifdef MEM8GB_SIM
#include "mem8gb_sim.h" /* a simulated kernel behind the same calls */
#else
#include <ps5/kernel.h>
#endif

/* What NeoEnabler's manager.c provides its headers under, by the same names so the vendored code is untouched.
 * memory_message, memory_target and memory_seq: memory_control.h defines them next to the controller, which this
 * file includes directly (the DATA path only; the older hypervisor path is not vendored). */
static int memory_data_blocked, memory_data_mode, memory_constructor;
static time_t memory_applied;
static int (*memory_wants8)(const char *);
static void (*memory_refused8)(const char *);
#define BM_LOG(...) mem8gb_log_line(__VA_ARGS__)
#define log_line mem8gb_log_line

/* Each of these has a console definition in mem8gb_dev.h and a simulated one in mem8gb_sim.h. */
static pid_t mem8gb_find_proc(const char *name);
static int mb_games(void);
static uint32_t mem8gb_fw_raw(void);
/* TSC cycles in the hold's wait budget: 3 s, the manager's LAUNCH_WAIT_S. */
static uint64_t mem8gb_cycles(void);
/* one step of the wait when the game has closed (half a second on the console; the test does not wait) */
static void mem8gb_pause(void);
#define find_proc mem8gb_find_proc
#ifndef MEM8GB_SIM
#include "mem8gb_dev.h"
#endif
#define BM_RETRY_PROTECTION 1 /* the port's: one more look at a failed protection walk (see budget_mount_hook.h) */

/* The upstream headers #pragma once; that is per include of the translation unit, so re-including them here
 * after the forward declarations above would skip them. They are included first, below, and the functions above
 * are only declared: the vendored code calls them, the definitions come with the glue at the end. */
static char memory_message[256] = "8GB Mode disabled (default)";
/* In DATA mode the controller's memory_check only calls mb_check on the older hypervisor path, which is not
 * vendored here (upstream src/neo_budget.h needs executable kernel .text, which 14.x doesn't allow). The fallback
 * is the same safe answer: not available. */
#include "neoenabler/neo_budget_data.h"
typedef struct { int state, access_ready; uint64_t text; unsigned char code[12]; char detail[192]; const void *layout; } mb_snapshot;
enum { MB_UNKNOWN = -1, MB_STOCK = 0, MB_8GIB = 1 };
static int mb_check(mb_snapshot *s) {
    if (s)
        memset(s, 0, sizeof(*s)), s->state = MB_UNKNOWN;
    return -1;
}
static int memory_text_poll(void) { return 6; }
static int memory_text_request(int enable) { (void)enable; return 6; }
static int memory_target;
static uint32_t memory_seq;
#include "neoenabler/budget_mount_hook.h"
/* memory_check, memory_wait_begin and memory_wait_step are the manager's other callers: not used here, and
 * this port builds with -Werror. They stay as upstream wrote them. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#include "neoenabler/budget_mount_control.h"
#pragma clang diagnostic pop

static int g_m8_installed; /* the hook was asked for */
static int g_m8_poll = -1; /* memory_poll's last answer */
static void mem8gb_keeper_start(void);
static void mem8gb_keeper_stop(void);
static int mem8gb_tick(void);
#ifdef HOST_TEST
#define MEM8GB_UNUSED __attribute__((unused))
#else
#define MEM8GB_UNUSED
#endif

static void mem8gb_said(int rc) {
    if (rc == 0 || rc == 5 || rc == 6)
        notify("%s", memory_message);
    else
        mem8gb_log_line("%s (result %d)", memory_message, rc);
}

/* Only RDR2's own starts get the budget. Another game's or a system dialog's mount is released at once. */
static int mem8gb_wants(const char *title) {
    return is_wanted_title(title);
}
static void mem8gb_refused(const char *title) {
    mem8gb_log_line("%s starts with the usual memory (released before any write)", title);
    notify("8 GiB memory: RDR2 restarts with its usual memory. The log says why.");
}

/* memory_init was tried. The setting is off (never 8 GiB) or the firmware is not one of the tables'. */
static int mem8gb_available(uint32_t fw) {
    return mbd_find_layout(fw) != NULL;
}

/* before the game starts. 0: the hook is in and the next RDR2 launch is held and reported. */
static int mem8gb_begin(void) {
    int rc;
    memory_wants8 = mem8gb_wants;
    memory_refused8 = mem8gb_refused;
    rc = memory_init(mem8gb_fw_raw(), mem8gb_cycles());
    g_m8_installed = 1;
    mem8gb_log_line("%s", memory_message);
    /* The hook goes in switched off and lets every start through until this (manager.c: memory_start). */
    if (bm.attached && !memory_data_blocked && bm_field(MS_ENABLED, 1)) {
        memory_data_blocked = 1;
        mem8gb_log_line("the launch hook couldn't be switched on");
    }
    g_m8_poll = memory_poll();
    if (rc || bm.fatal || memory_data_blocked) {
        if (strstr(bm.failure, "requires RWX")) /* ps-patch-system is what makes those pages writable */
            notify("8 GiB memory needs ps-patch-system. Load it, then press Play again. RDR2 starts with its usual memory.");
        else
            notify("8 GiB memory: the console wouldn't take it this time (%d). RDR2 starts with its usual memory.", rc);
        return rc ? rc : -1;
    }
    memory_request(1);
    mem8gb_log_line("requested: the next RDR2 start is held until the budget is set");
    mem8gb_keeper_start();
    return 0;
}

/* the game is there. Have it at 8 GiB, or say it didn't get it. */
static void mem8gb_started(const char *title) {
    if (memory_transaction.owned && !memory_transaction.restored) {
        mem8gb_log_line("%s runs with 8 GiB (experimental)", title);
        notify("8 GiB memory: on for this start of RDR2. It goes back when the game closes.");
    } else {
        bm_mailbox m;
        mem8gb_log_line("%s runs with its usual memory", title);
        if (!bm_mail(&m)) /* why: 0 starts seen = the hook was never asked, phase 4 = nobody answered it in time */
            mem8gb_log_line("the launch hook: on %u, starts seen %u, phase %u, refused %u, too late %u", m.enabled, m.seq, m.phase, m.refused, m.expired);
        notify("8 GiB memory: RDR2 runs with its usual memory this time. The log says why.");
    }
}

/* each second while the game starts and while it runs; 1 when the budget side is blocked */
static MEM8GB_UNUSED int mem8gb_tick(void) {
    int rc;
    if (!g_m8_installed)
        return 0;
    memory_data_tick();
    rc = memory_poll();
    if (rc != g_m8_poll) {
        mem8gb_said(rc);
        g_m8_poll = rc;
    }
    return rc == 5 || rc == 6 || memory_data_blocked || bm.fatal;
}

/* The same tick each second beside the wait for the game: the hold waits for this process, so it has to run
 * while the payload is waiting for the game to appear: the console's own start call takes seconds to return, and the
 * hold is in the middle of it. NeoEnabler's manager does everything in one thread instead. Here two threads use the
 * SDK's kernel calls, which can't be used by two at once, so each call takes klock.h's lock. */
#if defined(HOST_TEST) || defined(MEM8GB_SIM)
/* the host tests drive mem8gb_tick themselves between the steps */
static void mem8gb_keeper_start(void) {}
static void mem8gb_keeper_stop(void) {}
#else
static volatile int g_m8_ticking;
static void *mem8gb_keeper(void *arg) {
    (void)arg;
    while (g_m8_ticking) {
        mem8gb_tick();
        struct timespec t = {1, 0};
        nanosleep(&t, NULL);
    }
    return NULL;
}
static pthread_t g_m8_thread;
static int g_m8_thread_live;
static void mem8gb_keeper_start(void) {
    if (g_m8_ticking)
        return;
    g_m8_ticking = 1;
    g_klock_on = 1; /* two threads from here on */
    g_m8_thread_live = !pthread_create(&g_m8_thread, NULL, mem8gb_keeper, NULL);
    if (!g_m8_thread_live)
        g_m8_ticking = 0;
}
static void mem8gb_keeper_stop(void) {
    if (!g_m8_thread_live)
        return;
    g_m8_ticking = 0;
    pthread_join(g_m8_thread, NULL);
    g_m8_thread_live = 0;
}
#endif

/* The payload ends. Going while the game still has its 8 GiB would leave the budget raised and the launch gate shut,
 * and then no game starts until the console is restarted. So this stays for as long as a game is open, and then gives
 * the console half a minute to take the game's budget down. memory_data_tick puts the original back, after a fault
 * as well. */
static int mem8gb_finish(void) {
    unsigned closed = 0;
    mem8gb_keeper_stop();
    if (!g_m8_installed)
        return 0;
    while (memory_transaction.touched && !memory_transaction.restored && closed < 60) {
        memory_data_tick();
        if (memory_transaction.restored)
            break;
        if (mb_games() <= 0)
            closed++;
        mem8gb_pause();
    }
    if (memory_data_blocked || bm.fatal || (memory_transaction.touched && !memory_transaction.restored)) {
        mem8gb_log_line("not put back cleanly: %s", memory_message);
        notify("8 GiB memory: restart the console before you start another game. The log says why.");
        return 0;
    }
    if (memory_transaction.touched)
        mem8gb_log_line("%s", memory_message);
    if (memory_shutdown() == 0)
        mem8gb_log_line("the launch hook is out; the console is as it was before");
    else
        mem8gb_log_line("the launch hook stays in: %s", memory_message);
    g_m8_installed = 0;
    return 0;
}
#endif

/* The tests' stand-ins rename the vendored headers' waits and the PS5's process record. Both stay inside this file.
 * On the console the waits are real: NeoEnabler counts on them, for one before it clears its code out of the menu. */
#undef usleep
#undef kinfo_proc
