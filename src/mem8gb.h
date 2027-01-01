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
 *     1. mem8gb_begin sets up the manager, opts into 8 GiB, then enables and
 *        verifies launch reporting as a separate step. The hook holds ShellCore's BeginAppMount2 call for an
 *        application mount ("mount hold") until the budget is chosen.
 *     2. While the game starts (mem8gb_tick): memory_data_tick (budget_mount_control.h) reads the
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
#include <stdatomic.h>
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
#include "launch_metrics.h"
/* Observe the controller's existing results. No extra polling or decisions. */
#define bm_mail m8_read_event
#define mbd_read_snapshot m8_read_budget
#define mbd_constructor_budget_valid m8_check_budget
#include "neoenabler/budget_mount_control.h"
#undef mbd_constructor_budget_valid
#undef mbd_read_snapshot
#undef bm_mail
#pragma clang diagnostic pop

static int g_m8_installed; /* the hook was asked for */
static int g_m8_poll = -1; /* memory_poll's last answer */
static int mem8gb_keeper_start(void);
static int mem8gb_keeper_stop(void);

/* The launcher publishes the title once. Only the worker reads the controller while
 * it is running. Never copy a live transaction from the foreground thread. */
static atomic_int g_m8_seen;
static char g_m8_title[16];
static unsigned g_m8_checks, g_m8_after, g_m8_matches, g_m8_candidates;
static int g_m8_declined;
static enum { M8_PENDING, M8_UNCONFIRMED, M8_CONFIRMED } g_m8_reported;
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
    int wanted = is_wanted_title(title);
    g_m8_candidates++;
    g_m8_matches += (unsigned)wanted;
    return wanted;
}
static void mem8gb_refused(const char *title) {
    g_m8_declined = 1;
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
    memset(&m8_stats, 0, sizeof m8_stats);
    m8_stats.begin = m8_clock();
    atomic_store(&g_m8_seen, 0);
    g_m8_checks = g_m8_after = g_m8_matches = g_m8_candidates = 0;
    g_m8_reported = M8_PENDING;
    g_m8_declined = 0;
    memory_wants8 = mem8gb_wants;
    memory_refused8 = mem8gb_refused;
    rc = memory_init(mem8gb_fw_raw(), mem8gb_cycles());
    g_m8_installed = 1;
    mem8gb_log_line("%s", memory_message);
    g_m8_poll = memory_poll();
    if (rc || bm.fatal || memory_data_blocked) {
        if (strstr(bm.failure, "requires RWX")) /* ps-patch-system is what makes those pages writable */
            notify("8 GiB memory needs ps-patch-system. Load it, then press Play again. RDR2 starts with its usual memory.");
        else
            notify("8 GiB memory: the console wouldn't take it this time (%d). RDR2 starts with its usual memory.", rc);
        return rc ? rc : -1;
    }
    if ((rc = memory_request(1)) != 0) {
        mem8gb_log_line("memory request failed (rc=%d)", rc);
        notify("8 GiB memory request failed (%d). See port.log.", rc);
        return rc;
    }
    /* NeoEnabler v0.9.0 src/manager.c:memory_start enables reporting separately.
     * memory_request selects the policy but never subscribes to launch events.
     * Keep the manager's failure policy and verify the setting before starting. */
    bm_mailbox status;
    if (!bm.attached || bm_field(MS_ENABLED, 1) || bm_mail(&status) || status.enabled != 1) {
        memory_data_blocked = 1;
        snprintf(memory_message, sizeof memory_message, "launch reporting could not be verified");
        mem8gb_log_line("%s, cancelling automatic launch", memory_message);
        return -1;
    }
    mem8gb_log_line("launch reporting enabled and verified. setup_ms=%lu initial_sequence=%u",
                    m8_clock() - m8_stats.begin, status.seq);
    if ((rc = mem8gb_keeper_start()) != 0) {
        mem8gb_log_line("memory worker startup failed (rc=%d)", rc);
        notify("8 GiB memory worker did not start (%d). See port.log.", rc);
        return rc;
    }
    mem8gb_log_line("memory worker ready before launch. ready_ms=%lu", m8_clock() - m8_stats.begin);
    return 0;
}

/* Never hold up the graphics path. The worker checks a fresh result after this handoff. */
static void mem8gb_started(const char *title) {
    if (atomic_load(&g_m8_seen))
        return;
    snprintf(g_m8_title, sizeof(g_m8_title), "%s", title);
    atomic_store(&g_m8_seen, 1);
}

static void mem8gb_report(void) {
    if (g_m8_reported == M8_CONFIRMED)
        return;
    if (++g_m8_after == 1)
        mem8gb_log_line("game=%s polls=%u sequence=%u candidates=%u matches=%u owned=%d verified=%d",
                        g_m8_title, g_m8_checks, memory_seq, g_m8_candidates, g_m8_matches,
                        !!memory_transaction.owned, !!memory_constructor && !memory_data_blocked && !bm.fatal);
    if (memory_transaction.owned && !memory_transaction.restored) {
        if (!memory_constructor)
            return; /* ownership alone is not confirmation */
        mem8gb_log_line("%s runs with 8 GiB (experimental, budget verified)", g_m8_title);
        notify("8 GiB memory: on for this start of RDR2. Budget verified.");
        g_m8_reported = M8_CONFIRMED;
    } else if (g_m8_reported == M8_PENDING &&
               (g_m8_after >= 21 || (g_m8_checks >= 160 && g_m8_after >= 2) || g_m8_declined)) {
        const char *why = g_m8_declined ? "request declined" :
                          !memory_seq && m8_stats.read_errors == m8_stats.reads && m8_stats.reads ? "launch status unreadable" :
                          !memory_seq && m8_stats.disabled ? "launch reporting switched off" :
                          !memory_seq && m8_stats.read_errors ? "no launch event observed, some reads failed" :
                          !memory_seq ? "no launch event observed" :
                          !g_m8_candidates ? "no eligible launch event" :
                          !g_m8_matches ? "no matching RDR2 launch" : "no active allocation";
        mem8gb_log_line("%s: 8 GiB unconfirmed (%s, polls=%u)", g_m8_title, why, g_m8_checks);
        if (!g_m8_declined)
            notify("8 GiB memory unconfirmed: %s.", why);
        g_m8_reported = M8_UNCONFIRMED; /* a late verification can still be reported */
    }
}

/* If detection races a poll, only a subsequent completed poll can report the result. */
static MEM8GB_UNUSED int mem8gb_tick(void) {
    int rc, seen = atomic_load(&g_m8_seen);
    if (!g_m8_installed)
        return 0;
    unsigned long start = m8_clock();
    unsigned prior_checks = m8_stats.budget_checks;
    int measuring = !memory_transaction.owned && !g_m8_reported && g_m8_checks < 160;
    g_m8_checks++;
    memory_data_tick();
    m8_record_poll(start, measuring);
    if (m8_stats.budget_checks != prior_checks)
        mem8gb_log_line("allocation requested=8GiB actual_bytes=%llu actual_MiB=%llu expected_max_MiB=%llu match=%d verified_at_ms=%lu",
                        (unsigned long long)m8_stats.actual, (unsigned long long)(m8_stats.actual >> 20),
                        (unsigned long long)(m8_stats.expected_max >> 20), m8_stats.budget_match, m8_stats.budget_at);
    rc = memory_poll();
    if (rc != g_m8_poll) {
        mem8gb_said(rc);
        m8_metrics("state_change");
        g_m8_poll = rc;
    }
    if (rc == 5 || rc == 6 || memory_data_blocked || bm.fatal)
        return 1; /* keep the controller's error, never report a success */
    if (seen && g_m8_reported != M8_CONFIRMED) {
        int before = (int)g_m8_reported;
        mem8gb_report();
        if ((int)g_m8_reported != before)
            m8_metrics(g_m8_reported == M8_CONFIRMED ? "verified" : "unconfirmed");
        else if (g_m8_after == 1)
            m8_metrics("game_found");
        else if (g_m8_after == 6 && memory_transaction.owned && !memory_constructor)
            m8_metrics("waiting_for_budget");
    }
    return 0;
}

#ifndef HOST_TEST
static unsigned mem8gb_work(void) {
    int blocked = mem8gb_tick();
    if (blocked && g_m8_checks == 1)
        return 0;
    /* Limit fast polling to initial startup. Keep the existing one-second cadence
     * during gameplay, on refusal, and for the controller's verification/cleanup. */
    if (!blocked && !memory_transaction.owned && !g_m8_declined && !g_m8_reported && g_m8_checks < 160)
        return 50;
    return 1000;
}
#endif

#if defined(HOST_TEST) || defined(MEM8GB_SIM)
/* The deterministic simulator drives mem8gb_tick itself. */
static int mem8gb_keeper_start(void) { return 0; }
static int mem8gb_keeper_stop(void) { return 0; }
#else
#include "launch_worker.h"
static struct launch_worker g_m8_worker;
static int mem8gb_keeper_start(void) {
    g_klock_on = 1;
    int rc = launch_start(&g_m8_worker, mem8gb_work, 1500);
    if (rc == EAGAIN && !g_m8_worker.live) {
        mem8gb_log_line("worker resources busy, retrying once");
        launch_delay(50);
        rc = launch_start(&g_m8_worker, mem8gb_work, 1500);
    }
    return rc;
}
static int mem8gb_keeper_stop(void) {
    return launch_join(&g_m8_worker);
}
#endif

/* The payload ends. Going while the game still has its 8 GiB would leave the budget raised and the launch gate shut,
 * and then no game starts until the console is restarted. So this stays for as long as a game is open, and then gives
 * the console half a minute to take the game's budget down. memory_data_tick puts the original back, after a fault
 * as well. */
static int mem8gb_finish(void) {
    unsigned closed = 0;
    int rc = mem8gb_keeper_stop();
    if (rc) {
        mem8gb_log_line("cannot join memory worker (rc=%d)", rc);
        notify("8 GiB memory: restart the console before you start another game.");
        return -1;
    }
    if (!g_m8_installed)
        return 0;
    m8_metrics("worker_stopped");
    if (g_m8_checks)
        mem8gb_log_line("worker stopped after %u polls. Sequence=%u, candidates=%u, matches=%u, verified=%d",
                        g_m8_checks, memory_seq, g_m8_candidates, g_m8_matches, g_m8_reported == M8_CONFIRMED);
    while (memory_transaction.touched && !memory_transaction.restored && closed < 60) {
        memory_data_tick();
        if (memory_transaction.restored)
            break;
        if (mb_games() <= 0)
            closed++;
        mem8gb_pause();
    }
    mem8gb_log_line("cleanup changed=%d restored=%d blocked=%d fatal=%d close_waits=%u",
                    !!memory_transaction.touched, !!memory_transaction.restored, !!memory_data_blocked, !!bm.fatal, closed);
    if (memory_data_blocked || bm.fatal || (memory_transaction.touched && !memory_transaction.restored)) {
        mem8gb_log_line("not put back cleanly: %s", memory_message);
        notify("8 GiB memory: restart the console before you start another game. The log says why.");
        return -1;
    }
    if (memory_transaction.touched)
        mem8gb_log_line("%s", memory_message);
    if (memory_shutdown() == 0)
        mem8gb_log_line("the launch hook is out; the console is as it was before");
    else {
        mem8gb_log_line("the launch hook stays in: %s", memory_message);
        notify("8 GiB memory: restart the console before you start another game.");
        return -1;
    }
    g_m8_installed = 0;
    return 0;
}
#endif

/* The tests' stand-ins rename the vendored headers' waits and the PS5's process record. Both stay inside this file.
 * On the console the waits are real: NeoEnabler counts on them, for one before it clears its code out of the menu. */
#undef usleep
#undef kinfo_proc
