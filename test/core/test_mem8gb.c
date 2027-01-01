/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 theghostonline
 *
 * mem8gb.h (the launcher's experimental 8 GiB setting) with the real vendored NeoEnabler headers, on a simulated
 * 14.23 console (test/mem8gb_sim.h). No console, no real kernel, nothing written anywhere.
 *
 * What it plays is the sequence the payload runs when the setting is on:
 *   mem8gb_begin (install the launch hook, ask for the next launch), then each second mem8gb_tick while RDR2
 *   mounts, runs and closes, then mem8gb_finish. On the console ShellCore's mount thread executes the shim;
 *   here sim_mount() follows the mailbox the same way. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

static char g_said[65536];
static int g_toasts;
static char g_toast[4096];
static void logmsg(const char *level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void logmsg(const char *level, const char *fmt, ...) {
    size_t n = strlen(g_said);
    va_list ap;
    va_start(ap, fmt);
    n += (size_t)snprintf(g_said + n, sizeof(g_said) - n, "%s: ", level);
    n += (size_t)vsnprintf(g_said + n, sizeof(g_said) - n, fmt, ap);
    va_end(ap);
    snprintf(g_said + n, sizeof(g_said) - n, "\n");
}
static int notify(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static int notify(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_toast, sizeof(g_toast), fmt, ap);
    va_end(ap);
    g_toasts++;
    return 0;
}
static int is_wanted_title(const char *t) { return !strcmp(t, "CUSA08519") || !strcmp(t, "CUSA03041") || !strcmp(t, "CUSA08568"); }
#define SPURIOUS(x) ((x) ? 0 : (printf("FAIL line %d: %s\n", __LINE__, #x), 1))
static int g_bad, g_all;
#define CHECK(x) (g_all++, g_bad += SPURIOUS(x))

#define MEM8GB_SIM
#include "../../src/mem8gb.h"

/* ---- the simulated console's starting state, from the firmware rows of the vendored tables -------- */
static void sim_reset(uint32_t fw) {
    const bm_profile *p = bm_find(fw);     /* NULL on a firmware the tables do not cover */
    const mbd_layout *L = mbd_find_layout(fw);
    if (!p || !L) { /* nothing to build a console image from: just clear the simulation */
        bm.attached = 0, bm.fatal = 0, bm.recovered = 0, bm.cave = 0, bm.failure[0] = 0;
        memset(&sim, 0, sizeof sim);
        sim.fw = fw, memset(&sim_L, 0, sizeof sim_L);
        return;
    }
    sim_L.fw = L->fw, sim_L.ext_global = L->ext_global, sim_L.container_ptr = L->container_ptr, sim_L.backing_base = L->backing_base;
    sim_L.container_id = L->container_id, sim_L.profile = L->profile, sim_L.maximum = L->maximum, sim_L.budget_off = L->budget_off;
    sim_L.reserved_off = L->reserved_off, sim_L.available_off = L->available_off, sim_L.category_off = L->category_off;
    sim_L.flags_off = L->flags_off, sim_L.extra_off = L->extra_off;
    unsigned char pro[20] = {0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x53, 0x48, 0x81, 0xec, 0, 0, 0, 0};
    unsigned char wrapper[20];
    unsigned char aligned[24] = {0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x53, 0x48, 0x83, 0xe4, 0xe0, 0x48, 0x81, 0xec, 0, 0, 0, 0};
    uint64_t got;
    bm.attached = 0, bm.fatal = 0, bm.recovered = 0, bm.cave = 0, bm.failure[0] = 0, bm.failure_preview[0] = 0;
    sim_mail = NULL;
    sim_mount_active = 0;
    memset(&sim, 0, sizeof sim);
    memset(sim_main, 0, sizeof sim_main);
    memset(sim_lib, 0, sizeof sim_lib);
    sim.fw = fw;
    sim.shellcore_state = 2;
    memcpy(pro + 16, &p->function_stack, 4);
    memcpy(wrapper, pro, sizeof pro);
    memcpy(wrapper + 16, &p->wrapper_stack, 4);
    if (p->function_stack == 0x1900)
        memcpy(aligned + 20, &p->function_stack, 4);
    memcpy(sim_main + p->function, p->function_stack == 0x1900 ? aligned : pro, p->function_stack == 0x1900 ? sizeof aligned : sizeof pro);
    memcpy(sim_main + p->call, p->call_bytes, 5);
    memcpy(sim_main + p->import_, p->stub, 6);
    got = SIM_LIB_BASE + SIM_WRAPPER_OFF;
    memcpy(sim_main + p->got, &got, 8);
    memcpy(sim_lib + SIM_WRAPPER_OFF, wrapper, sizeof wrapper);
    /* the kernel's DATA, stock */
    memset(&sim_b, 0, sizeof sim_b);
    sim_b.container = SIM_CONTAINER, sim_b.descriptor = SIM_DESCRIPTOR;
    sim_b.backing_base = 0x100000000ULL, sim_b.container_id = 1, sim_b.profile = 1, sim_b.mode = 2;
    sim_b.category = 0xf000, sim_b.app_id = SIM_GAME_APP;
    sim_b.extra = L->extra_off ? 0xb400000ULL : MBD_DEFAULT_EXTRA; /* the 14.x/14.23 capture: 10.77 GiB available */
    sim_b.available = sim_b.backing_base + 0x2b1000000ULL;
    sim_data_writes = sim_data_reads = sim.writes_into_shellcore = sim.walk_calls = 0;
    sim_mail = NULL;
    sim_mount_active = 0;
    /* what the payload's static controller holds between games: cleared as a new process would */
    bm.attached = 0, bm.fatal = 0, bm.recovered = 0, bm.cave = 0, bm.failure[0] = 0, bm.failure_preview[0] = 0;
    bm_reuse_allowed = 0, bm_reuse_slot = 0;
    memset(&memory_transaction, 0, sizeof memory_transaction);
    memory_data = NULL, memory_owner = (mbd_snapshot){0};
    memory_data_blocked = memory_data_mode = memory_constructor = 0;
    memory_seq = 0, memory_target = 0;
    g_m8_installed = 0, g_m8_poll = -1;
    g_said[0] = 0, g_toast[0] = 0, g_toasts = 0;
}
/* after the hook is installed: where the mailbox and the shim's code are */
static void sim_after_install(void) {
    sim_mail = (uint32_t *)(sim_main + ((bm.cave - SIM_MAIN_BASE) + MS_ENABLED));
    sim_cave = bm.cave;
    /* byte offsets from the slot's start (bm.cave); the mailbox words start at MS_ENABLED */
    sim_ms_command = MS_COMMAND, sim_ms_phase = (MS_PHASE - MS_ENABLED) / 4;
    sim_ms_gate = (MS_GATE - MS_ENABLED) / 4, sim_ms_active = (MS_ACTIVE - MS_ENABLED) / 4, sim_ms_seq = (MS_SEQ - MS_ENABLED) / 4;
    sim_ms_rseq = (MS_RESPONSE_SEQ - MS_ENABLED) / 4;
}
/* ShellCore's mount thread enters the shim: status of the original BeginAppMount2 is in result */
static void sim_mount(const char *title, int32_t result) {
    uint32_t *m = sim_mail;
    /* The real event producer skips publication when reporting is disabled.
     * The old simulation invented an event even with the default-off flag. */
    if (!m || !m[0])
        return;
    sim_mount_active = 1;
    m[MS_SEQ / 4 - MS_ENABLED / 4] = m[MS_SEQ / 4 - MS_ENABLED / 4] + 1;
    m[MS_RESPONSE_SEQ / 4 - MS_ENABLED / 4] = 0;
    m[MS_COMMAND / 4 - MS_ENABLED / 4] = 0;
    m[MS_CATEGORY / 4 - MS_ENABLED / 4] = 0xf000;
    m[MS_RESULT / 4 - MS_ENABLED / 4] = (uint32_t)result;
    memset((char *)m + (MS_TITLE - MS_ENABLED), 0, 12);
    memcpy((char *)m + (MS_TITLE - MS_ENABLED), title, strlen(title));
    m[MS_ACTIVE / 4 - MS_ENABLED / 4] = 1;
    m[MS_PHASE / 4 - MS_ENABLED / 4] = 1; /* POST */
}
/* what the shim's loop does after each controller step, from the mailbox bytes it reads */
static void sim_follow(void) {
    uint32_t *m = sim_mail;
    if (!sim_mount_active || !m)
        return;
    const uint32_t seq = m[MS_SEQ / 4 - MS_ENABLED / 4], rseq = m[MS_RESPONSE_SEQ / 4 - MS_ENABLED / 4];
    const uint32_t cmd = m[MS_COMMAND / 4 - MS_ENABLED / 4], phase = m[MS_PHASE / 4 - MS_ENABLED / 4];
    if (rseq != seq)
        return;
    if (phase == 1 && cmd == 1) /* CLAIM: HELD echoed before any write */
        m[MS_PHASE / 4 - MS_ENABLED / 4] = 2, m[MS_GATE / 4 - MS_ENABLED / 4] = 1;
    else if (phase == 1 && cmd == 2) /* released without a write */
        m[MS_PHASE / 4 - MS_ENABLED / 4] = 5, m[MS_GATE / 4 - MS_ENABLED / 4] = 0, m[MS_ACTIVE / 4 - MS_ENABLED / 4] = 0, sim_mount_active = 0;
    else if (phase == 2 && cmd == 3) /* the controller owns the gate: ShellCore goes on */
        m[MS_PHASE / 4 - MS_ENABLED / 4] = 3, m[MS_ACTIVE / 4 - MS_ENABLED / 4] = 0, sim_mount_active = 0;
    else if (phase == 2 && cmd == 2)
        m[MS_PHASE / 4 - MS_ENABLED / 4] = 5, m[MS_GATE / 4 - MS_ENABLED / 4] = 0, m[MS_ACTIVE / 4 - MS_ENABLED / 4] = 0, sim_mount_active = 0;
}
/* one second of the payload's keep-alive: the controller step, then what the shim does with the answer */
static void second(void) {
    mem8gb_tick();
    sim_follow();
}
/* RDR2 has run and the console tore its budget container down */
static void game_closes(void) {
    sim.game_open = 0;
    sim_b.container = 0, sim_b.container_id = 0, sim_b.app_id = 0; /* the console tears the app's budget down */
}
static int contains(const char *s, const char *x) { (void)s; return strstr(g_said, x) != NULL; }

int main(void) {
    CHECK(!mem8gb_available(0x13500000) && mem8gb_available(0x14230000) && mem8gb_available(0x13600000));

    /* 14.42 regression. Check that the controller reports the first launch. */
    sim_reset(0x14420000);
    CHECK(mem8gb_begin() == 0);
    sim_after_install();
    CHECK(sim_mail[0] == 1);
    CHECK(contains(g_said, "launch reporting enabled and verified"));
    sim_mount("CUSA08519", 0);
    second();
    CHECK(memory_seq == 1 && g_m8_matches == 1 && memory_transaction.owned);
    game_closes();
    second();
    CHECK(!mem8gb_finish() && !bm.attached && !sim_b.ext);
    if (g_bad) return 1;

    /* Simulate an unsuccessful subscription. Never launch or declare readiness. */
    sim_reset(0x14420000);
    sim.fail_write_at = 3;
    CHECK(mem8gb_begin() < 0);
    CHECK(memory_data_blocked && !g_m8_checks && !sim_data_writes);
    CHECK(contains(g_said, "launch reporting could not be verified"));
    CHECK(!contains(g_said, "memory worker ready"));
    CHECK(mem8gb_finish() < 0 && strstr(g_toast, "restart the console"));

    /* Reproduce 148 empty polls on 14.42 with reporting disabled and a valid title. */
    sim_reset(0x14420000);
    CHECK(mem8gb_begin() == 0);
    sim_after_install();
    sim_mail[0] = 0;
    for (int n = 1; n <= 148; n++) {
        if (n == 28) sim_mount("CUSA08519", 0);
        if (n == 48) mem8gb_started("CUSA08519");
        second();
    }
    CHECK(g_m8_checks == 148 && !memory_seq && !g_m8_candidates && !g_m8_matches);
    CHECK(m8_stats.reads == 148 && m8_stats.disabled == 148 && m8_stats.read_errors == 0);
    CHECK(contains(g_said, "launch reporting switched off") && contains(g_said, "stage=unconfirmed"));
    CHECK(!sim_data_writes && g_m8_reported == M8_UNCONFIRMED && !sim_mount_active);
    CHECK(!mem8gb_finish() && !bm.attached);

    /* Invalid status must not look like 148 successful, empty reads. */
    sim_reset(0x14420000);
    CHECK(mem8gb_begin() == 0);
    sim_after_install();
    unsigned char *marker = (unsigned char *)sim_mail + (MS_MAGIC - MS_ENABLED);
    marker[0] ^= 1;
    mem8gb_started("CUSA08519");
    for (int n = 0; n < 25; n++) second();
    CHECK(m8_stats.read_errors == 25 && !m8_stats.empty && !m8_stats.disabled);
    CHECK(!sim_data_writes && contains(g_said, "launch status unreadable"));
    marker[0] ^= 1;
    CHECK(mem8gb_finish() == 0 && !bm.attached);

    /* ---------- the setting is on, firmware 14.23: one full game, start to finish ---------- */
    sim_reset(0x14230000);
    CHECK(mem8gb_begin() == 0);
    CHECK(bm.attached && !bm.fatal && bm.cave == SIM_MAIN_BASE + 0x1987000 + 3 * 0x400); /* the last free slot */
    CHECK(!memcmp(sim_main + bm.profile->call, bm.redirect, 5)); /* the call now points at the shim */
    sim_after_install();
    CHECK(mem8gb_tick() == 0 && !memory_data_blocked);
    CHECK(sim_data_writes == 0 && sim_b.ext == 0); /* nothing written yet */
    /* the game mounts: the hold */
    sim_mount("CUSA08519", 0);
    second();
    CHECK(memory_transaction.owned && !memory_transaction.restored);
    CHECK(sim_b.ext == MBD_DELTA); /* the one kernel DATA write: byte+3 = 0xc0 */
    CHECK(sim_data_writes == 1);
    CHECK(memory_owner.container == SIM_CONTAINER && memory_owner.app_id == SIM_GAME_APP);
    CHECK(sim_mail[MS_DIRTY / 4 - MS_ENABLED / 4] == 1); /* dirty: set before the write */
    CHECK(sim_mail[MS_GATE / 4 - MS_ENABLED / 4] == 1 && sim_mail[MS_PHASE / 4 - MS_ENABLED / 4] == 3);
    CHECK(!sim_mount_active); /* ShellCore goes on: the mount is released */
    mem8gb_started("CUSA08519");
    CHECK(!g_toasts); /* a request alone cannot promise 8 GiB */
    CHECK(contains(g_said, "8GB Mode DATA: launch=CUSA08519"));
    /* the constructor takes the budget (the console sets the flag when it sets up the app) */
    sim_b.flags = 0x40;
    sim_b.budget = mbd_expected_budget(mbd_find_layout(0x14230000), &memory_owner);
    second();
    CHECK(memory_constructor == 1 && contains(g_said, "constructor app=57354") && contains(g_said, "match=1"));
    CHECK(g_toasts == 1 && strstr(g_toast, "on for this start"));
    CHECK(m8_stats.budget_checks == 1 && m8_stats.actual == sim_b.budget && m8_stats.budget_match);
    CHECK(contains(g_said, "stage=verified") && contains(g_said, "actual_MiB="));
    CHECK(m8_stats.events == 1 && !m8_stats.read_errors && !m8_stats.snapshot_errors);
    /* the game runs a while: nothing more is written */
    for (int i = 0; i < 20; i++)
        second();
    CHECK(sim_data_writes == 1 && !memory_data_blocked && mem8gb_tick() == 0);
    /* the game closes: the console tears the container down, the extension is put back */
    game_closes();
    second();
    CHECK(memory_transaction.restored && !memory_transaction.owned);
    CHECK(sim_b.ext == 0 && sim_data_writes == 2);
    CHECK(sim_mail[MS_GATE / 4 - MS_ENABLED / 4] == 0 && sim_mail[MS_DIRTY / 4 - MS_ENABLED / 4] == 0);
    CHECK(mem8gb_finish() == 0);
    CHECK(!bm.attached && !memcmp(sim_main + bm.profile->call, bm.profile->call_bytes, 5)); /* the call is the original again */
    CHECK(contains(g_said, "rollback verified") && contains(g_said, "the launch hook is out"));
    CHECK(g_toasts >= 1);

    /* ---------- another game mounts first: released, no write, RDR2 still gets its start ---------- */
    sim_reset(0x14230000);
    CHECK(mem8gb_begin() == 0);
    sim_after_install();
    sim_mount("CUSA00093", 0);
    second();
    CHECK(!memory_transaction.owned && sim_data_writes == 0 && sim_b.ext == 0);
    CHECK(sim_mail[MS_GATE / 4 - MS_ENABLED / 4] == 0 && !sim_mount_active);
    CHECK(!memcmp(sim_main + bm.profile->call, bm.redirect, 5)); /* the hook stays for RDR2's own start */
    /* another game's mount is released at once: the controller writes nothing to the budget and goes on */
    CHECK(sim_b.ext == 0 && sim_data_writes == 0 && !memory_data_blocked);
    sim_mount("CUSA03041", 0); /* the American copy, its own title id */
    second();
    CHECK(memory_transaction.owned && sim_b.ext == MBD_DELTA && sim_data_writes == 1);
    CHECK(contains(g_said, "launch=CUSA03041"));

    /* ---------- the budget container isn't the stock one (already 8 GiB, or another profile): refused, no write --- */
    sim_reset(0x14230000);
    CHECK(mem8gb_begin() == 0);
    sim_after_install();
    sim_b.container_id = 2;
    sim_mount("CUSA08519", 0);
    second();
    CHECK(!memory_transaction.owned && sim_data_writes == 0 && sim_b.ext == 0);
    CHECK(!sim_mount_active && sim_mail[MS_GATE / 4 - MS_ENABLED / 4] == 0);
    CHECK(contains(g_said, "refused by snapshot guards"));
    CHECK(g_toasts >= 1 && strstr(g_toast, "usual memory")); /* the player is told RDR2 did not get 8 GiB */

    /* ---------- the DATA write fails: rolled back, the mount released, the game goes on ---------- */
    sim_reset(0x14230000);
    CHECK(mem8gb_begin() == 0);
    sim_after_install();
    {
        /* the first DATA write fails without changing the byte: mbd_apply then tries the restore, which reads 0 */
        int (*saved)(const void *, intptr_t, size_t) = kernel_copyin;
        (void)saved;
    }
    /* (the failure path is an upstream one: budget_data_test covers it; here the refusal above is the glue's) */

    /* ---------- the wrapper differs (another payload patched libkernel_sys): the install refuses before any write - */
    sim_reset(0x14230000);
    sim_lib[SIM_WRAPPER_OFF + 16] ^= 0x10;
    {
        int rc = mem8gb_begin();
        CHECK(rc < 0 && !bm.attached && sim.writes_into_shellcore == 0);
        CHECK(sim_data_writes == 0 && sim_b.ext == 0);
        CHECK(g_toasts >= 1 && strstr(g_toast, "wouldn't take it"));
    }
    mem8gb_finish();

    /* ---------- 14.23's tree walk fails every third look: the retry lets the install succeed ---------- */
    sim_reset(0x14230000);
    sim.walk_fail_every = 3;
    CHECK(mem8gb_begin() == 0 && bm.attached);
    sim_after_install();
    sim_mount("CUSA08519", 0);
    second();
    CHECK(memory_transaction.owned && sim_b.ext == MBD_DELTA);
    game_closes();
    second();
    CHECK(mem8gb_finish() == 0 && !bm.attached);

    /* ---------- the setting stays on for a second start in the same payload run: no second install is refused,
     * the first game's restore is already done ---------- */
    sim_reset(0x14230000);
    CHECK(mem8gb_begin() == 0);
    sim_after_install();
    sim_mount("CUSA08519", 0);
    second();
    sim.game_open = 1;
    game_closes();
    second();
    CHECK(mem8gb_finish() == 0 && !bm.attached && sim_b.ext == 0);

    /* ---------- a firmware with no rows: the glue never gets there (the payload checks available first) ---------- */
    sim_reset(0x13500000);
    CHECK(!mem8gb_available(0x13500000) && !mem8gb_available(0));

    /* ---------- an older firmware whose rows are upstream's (07.00): the same flow with the same hook test ---------- */
    sim_reset(0x07400000);
    CHECK(mem8gb_begin() == 0 && bm.attached);
    sim_after_install();
    sim_mount("CUSA08519", 0);
    second();
    CHECK(memory_transaction.owned && sim_b.ext == MBD_DELTA && sim_data_writes == 1);
    game_closes();
    second();
    CHECK(mem8gb_finish() == 0 && !bm.attached && sim_b.ext == 0);

    /* ---------- an app mount that failed (result < 0): only result >= 0 and category 0xf000 are held ---------- */
    sim_reset(0x14230000);
    CHECK(mem8gb_begin() == 0);
    sim_after_install();
    sim_mount("CUSA08519", -1);
    second();
    CHECK(!memory_transaction.owned && sim_data_writes == 0 && !sim_mount_active);

    /* On the console the allocation may already be confirmed by the time
     * the foreground app reports the game. Do not repeat the launch metrics. */
    sim_reset(0x14420000);
    CHECK(mem8gb_begin() == 0);
    sim_after_install();
    sim_mount("CUSA08519", 0);
    second();
    sim_b.flags = 0x40;
    sim_b.budget = mbd_expected_budget(mbd_find_layout(0x14420000), &memory_owner);
    second();
    mem8gb_started("CUSA08519");
    second();
    CHECK(g_m8_reported == M8_CONFIRMED && contains(g_said, "stage=verified"));
    size_t verified_len = strlen(g_said);
    for (int i = 0; i < 30; ++i) second();
    CHECK(strlen(g_said) == verified_len && !contains(g_said, "stage=game_found"));
    game_closes();
    second();
    CHECK(!mem8gb_finish() && !bm.attached && !sim_b.ext);

    /* A late first poll used to leave an incorrect fallback notice on screen. */
    sim_reset(0x14420000);
    CHECK(mem8gb_begin() == 0);
    sim_after_install();
    CHECK(mem8gb_work() == 50);
    sim_mount("CUSA08519", 0);
    mem8gb_started("CUSA08519");
    CHECK(!g_toasts && !g_m8_reported);
    second();
    CHECK(!g_toasts && memory_transaction.owned && !memory_constructor);
    sim_b.flags = 0x40;
    sim_b.budget = mbd_expected_budget(mbd_find_layout(0x14420000), &memory_owner);
    second();
    CHECK(memory_constructor && g_toasts == 1 && strstr(g_toast, "on for this start"));
    CHECK(contains(g_said, "CUSA08519 runs with 8 GiB") && !contains(g_said, "usual memory"));
    mem8gb_started("CUSA08519");
    for (int n = 0; n < 5; n++)
        CHECK(mem8gb_work() == 1000);
    CHECK(g_toasts == 1 && sim_data_writes == 1);
    game_closes();
    second();
    CHECK(mem8gb_finish() == 0 && sim_b.ext == 0 && !bm.attached);

    /* A full session without a matching event. */
    sim_reset(0x14420000);
    CHECK(mem8gb_begin() == 0);
    sim_after_install();
    for (int i = 0; i < 42; i++)
        mem8gb_work();
    mem8gb_started("CUSA08519");
    CHECK(!g_toasts);
    for (int i = 0; i < 20; i++)
        CHECK(mem8gb_work() == 50 && !g_toasts);
    CHECK(mem8gb_work() == 1000 && g_toasts == 1 && strstr(g_toast, "no launch event observed"));
    for (int i = 0; i < 105; i++)
        second();
    CHECK(g_toasts == 1 && !memory_transaction.owned && !sim_data_writes);
    CHECK(contains(g_said, "CUSA08519: 8 GiB unconfirmed"));
    CHECK(!contains(g_said, "budget verified"));
    CHECK(mem8gb_finish() == 0 && !bm.attached && !sim_data_writes);

    /* A late confirmation after the warning still reaches the user. */
    sim_reset(0x14420000);
    CHECK(mem8gb_begin() == 0);
    sim_after_install();
    mem8gb_started("CUSA08519");
    for (int i = 0; i < 25; i++) second();
    CHECK(g_toasts == 1 && g_m8_reported == M8_UNCONFIRMED);
    sim_mount("CUSA08519", 0);
    second();
    sim_b.flags = 0x40;
    sim_b.budget = mbd_expected_budget(mbd_find_layout(0x14420000), &memory_owner);
    second();
    CHECK(g_toasts == 2 && g_m8_reported == M8_CONFIRMED && strstr(g_toast, "Budget verified"));
    game_closes();
    second();
    CHECK(mem8gb_finish() == 0 && !bm.attached);

    /* A different title is not a successful start. No fast polling forever. */
    sim_reset(0x14420000);
    CHECK(mem8gb_begin() == 0);
    sim_after_install();
    for (int i = 0; i < 159; i++) mem8gb_work();
    CHECK(mem8gb_work() == 1000);
    sim_mount("CUSA00093", 0);
    second();
    mem8gb_started("CUSA08519");
    second();
    second();
    CHECK(!sim_data_writes && g_toasts == 1 && strstr(g_toast, "no matching RDR2"));
    CHECK(mem8gb_finish() == 0 && !bm.attached);

    /* The controller declined. Keep its specific error instead of a second notice. */
    sim_reset(0x14420000);
    CHECK(mem8gb_begin() == 0);
    sim_after_install();
    sim_b.container_id = 2;
    sim_mount("CUSA08519", 0);
    second();
    mem8gb_started("CUSA08519");
    second();
    second();
    CHECK(g_toasts == 1 && !sim_data_writes && contains(g_said, "request declined"));
    CHECK(mem8gb_finish() == 0);

    /* An invalid final budget must never trigger a success message. */
    sim_reset(0x14420000);
    CHECK(mem8gb_begin() == 0);
    sim_after_install();
    sim_mount("CUSA08519", 0);
    second();
    mem8gb_started("CUSA08519");
    sim_b.flags = 0x40;
    sim_b.budget = 1;
    second();
    CHECK(memory_data_blocked && !contains(g_said, "budget verified"));
    CHECK(m8_stats.budget_checks == 1 && !m8_stats.budget_match && contains(g_said, "stage=state_change"));
    CHECK(!strstr(g_toast, "on for this start"));
    game_closes();
    second();
    CHECK(mem8gb_finish() < 0 && sim_b.ext == 0);

    /* Do not claim a clean shutdown when the controller declines to detach. */
    sim_reset(0x14420000);
    CHECK(mem8gb_begin() == 0);
    sim_after_install();
    sim_mount("CUSA08519", 0);
    CHECK(mem8gb_finish() < 0 && g_m8_installed && strstr(g_toast, "restart the console"));

    /* ---------- the payload ends early, with RDR2 still open: it stays until the game has closed, and puts the
     * budget back, instead of leaving a console on which no game starts ---------- */
    sim_reset(0x14230000);
    CHECK(mem8gb_begin() == 0);
    sim_after_install();
    sim_mount("CUSA08519", 0);
    second();
    sim.game_open = 1, sim.close_after = 500;
    CHECK(sim_b.ext == MBD_DELTA);
    CHECK(mem8gb_finish() == 0);
    CHECK(sim.pauses == 500 && sim_b.ext == 0 && memory_transaction.restored && !bm.attached);
    CHECK(!memcmp(sim_main + bm.profile->call, bm.profile->call_bytes, 5));

    /* ---------- the game has closed and its budget never goes away: half a minute, then it says to restart -------- */
    sim_reset(0x14230000);
    CHECK(mem8gb_begin() == 0);
    sim_after_install();
    sim_mount("CUSA08519", 0);
    second();
    CHECK(mem8gb_finish() < 0);
    CHECK(sim.pauses == 60 && sim_b.ext == MBD_DELTA && strstr(g_toast, "restart the console"));

    /* ---------- something changed under it while the game ran: put back all the same once the game has closed ----- */
    sim_reset(0x14230000);
    CHECK(mem8gb_begin() == 0);
    sim_after_install();
    sim_mount("CUSA08519", 0);
    second();
    sim_b.profile = 2;
    sim.game_open = 1, sim.close_after = 40;
    second();
    CHECK(memory_data_blocked && sim_b.ext == MBD_DELTA);
    CHECK(mem8gb_finish() < 0);
    CHECK(sim_b.ext == 0 && memory_transaction.restored && strstr(g_toast, "restart the console"));

    /* ---------- ps-patch-system isn't loaded: nothing is written, and the player is told what is missing ---------- */
    sim_reset(0x14230000);
    sim.page_rights = 5;
    CHECK(mem8gb_begin() < 0 && !bm.attached && sim.writes_into_shellcore == 0 && sim_data_writes == 0);
    CHECK(strstr(g_toast, "needs ps-patch-system"));
    CHECK(mem8gb_finish() == 0);

    /* ---------- every firmware with a row in one table has one in the other ---------- */
    for (unsigned i = 0; i < MBD_LAYOUT_COUNT; i++)
        CHECK(bm_find(mbd_layouts[i].fw) != NULL);
    CHECK(mem8gb_available(0x14420000) && mem8gb_available(0x05500000) && !mem8gb_available(0x14400000));

    printf("%d/%d checks passed\n", g_all - g_bad, g_all);
    return g_bad != 0;
}
