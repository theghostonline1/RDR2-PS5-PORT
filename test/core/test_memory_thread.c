/* SPDX-License-Identifier: GPL-3.0-only
 * Production scheduler, simulated console. Signal detection from the foreground
 * while the second callback is busy. Only the worker drives the simulation. */
#define main simulated_controller_test
#include "test_mem8gb.c"
#undef main
#include "../../src/launch_worker.h"

static atomic_int stage;
static unsigned job(void) {
    if (g_m8_checks == 1) {
        atomic_store(&stage, 1);
        while (atomic_load(&stage) == 1)
            launch_delay(1);
        sim_mount("CUSA08519", 0);
    }
    if (g_m8_checks == 2) {
        sim_b.flags = 0x40;
        sim_b.budget = mbd_expected_budget(mbd_find_layout(0x14420000), &memory_owner);
    }
    unsigned delay = mem8gb_work();
    sim_follow();
    if (!delay)
        return 0;
    if (g_m8_checks == 4)
        atomic_store(&stage, 3);
    return 2; /* advance virtual time */
}
static int wait_for(int n) {
    for (int i = 0; i < 1000; i++) {
        if (atomic_load(&stage) == n)
            return 1;
        launch_delay(1);
    }
    return 0;
}
int main(void) {
    for (int pass = 0; pass < 20; pass++) {
        struct launch_worker w = {0};
        atomic_store(&stage, 0);
        sim_reset(0x14420000);
        CHECK(mem8gb_begin() == 0);
        sim_after_install();
        CHECK(launch_start(&w, job, 1000) == 0);
        CHECK(wait_for(1));
        mem8gb_started("CUSA08519");
        atomic_store(&stage, 2);
        CHECK(wait_for(3));
        CHECK(!launch_join(&w));
        CHECK(g_toasts == 1 && strstr(g_toast, "Budget verified") && g_m8_reported == M8_CONFIRMED);
        CHECK(!contains(g_said, "unconfirmed") && g_m8_matches == 1 && sim_data_writes == 1);
        game_closes();
        second();
        CHECK(mem8gb_finish() == 0 && sim_b.ext == 0 && !bm.attached);
    }
    printf("%d/%d checks passed\n", g_all - g_bad, g_all);
    return g_bad != 0;
}
