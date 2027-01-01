/* SPDX-License-Identifier: GPL-3.0-only
 * Exercise the production scheduler with actual pthreads and inert callbacks.
 * There are no SDK calls here. */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <errno.h>
static int create_error;
static int create_for_test(pthread_t *t, const pthread_attr_t *a, void *(*fn)(void *), void *arg) {
    return create_error ? create_error : pthread_create(t, a, fn, arg);
}
#define pthread_create create_for_test
#include "../../src/launch_worker.h"
#undef pthread_create

static int total;
#define EXPECT(cond) do { total++; if (!(cond)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #cond); exit(1); } } while (0)
static atomic_int calls, done, hold, busy, entered, release;
static unsigned slow_first(void) {
    if (atomic_fetch_add(&calls, 1) == 0) {
        launch_delay(25);
        atomic_store(&done, 1);
    }
    return 5;
}
static unsigned fail_first(void) { return 0; }
static unsigned late_first(void) {
    atomic_store(&busy, 1);
    launch_delay(80);
    atomic_store(&busy, 0);
    return 5;
}
static unsigned in_flight(void) {
    if (atomic_load(&hold)) {
        atomic_store(&entered, 1);
        while (!atomic_load(&release))
            launch_delay(1);
    }
    return 2;
}
int main(void) {
    struct launch_worker w = {0};
    create_error = EAGAIN;
    EXPECT(launch_start(&w, slow_first, 250) == EAGAIN);
    EXPECT(!w.live && !atomic_load(&calls) && !atomic_load(&w.run));
    EXPECT(launch_join(&w) == 0);
    create_error = 0;
    EXPECT(launch_start(&w, slow_first, 1000) == 0);
    EXPECT(atomic_load(&done) && w.live);
    EXPECT(launch_start(&w, slow_first, 200) == EBUSY);
    EXPECT(launch_join(&w) == 0 && !w.live);
    int count = atomic_load(&calls);
    launch_delay(15);
    EXPECT(atomic_load(&calls) == count);
    EXPECT(launch_start(&w, fail_first, 1000) == ECANCELED);
    EXPECT(launch_join(&w) == 0);
    EXPECT(launch_start(&w, late_first, 5) == ETIMEDOUT);
    EXPECT(launch_join(&w) == 0 && !atomic_load(&busy));
    EXPECT(launch_start(&w, in_flight, 1000) == 0);
    atomic_store(&hold, 1);
    for (int i = 0; i < 500 && !atomic_load(&entered); ++i) launch_delay(2);
    EXPECT(atomic_load(&entered));
    atomic_store(&release, 1);
    EXPECT(!launch_join(&w) && !w.live);
    EXPECT(!launch_join(&w));
    printf("%d/%d checks passed\n", total, total);
    return 0;
}
