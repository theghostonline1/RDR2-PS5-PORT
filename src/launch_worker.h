/* SPDX-License-Identifier: GPL-3.0-only
 * Single background job. Only the main thread starts and joins it. The worker is ready
 * to accept a launch once its first callback completes.
 * A callback returns the delay to its next run in ms, or zero on a startup error. */
#ifndef PORT_LAUNCH_WORKER_H
#define PORT_LAUNCH_WORKER_H
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <time.h>

struct launch_worker {
    pthread_t thread;
    int live;
    atomic_int run, ready;
    unsigned (*step)(void);
};

static void launch_delay(unsigned ms) {
    struct timespec t = {ms / 1000, (long)(ms % 1000) * 1000000L};
    while (nanosleep(&t, &t) && errno == EINTR) {}
}

static void *launch_loop(void *arg) {
    struct launch_worker *w = arg;
    while (atomic_load(&w->run)) {
        unsigned ms = w->step();
        if (!atomic_load(&w->ready))
            atomic_store(&w->ready, ms ? 1 : -1);
        if (!ms || !atomic_load(&w->run))
            break;
        launch_delay(ms);
    }
    return NULL;
}

static int launch_join(struct launch_worker *w) {
    if (!w->live)
        return 0;
    atomic_store(&w->run, 0);
    int rc = pthread_join(w->thread, NULL);
    if (!rc)
        w->live = 0;
    return rc;
}

/* Caller joins even after a timeout. Never run cleanup concurrently with a late callback. */
static int launch_start(struct launch_worker *w, unsigned (*step)(void), unsigned wait_ms) {
    if (w->live)
        return EBUSY;
    atomic_store(&w->ready, 0);
    atomic_store(&w->run, 1);
    w->step = step;
    int rc = pthread_create(&w->thread, NULL, launch_loop, w);
    if (rc) {
        atomic_store(&w->run, 0);
        return rc;
    }
    w->live = 1;
    for (unsigned elapsed = 0; ; elapsed += 5) {
        int ready = atomic_load(&w->ready);
        if (ready)
            return ready > 0 ? 0 : ECANCELED;
        if (elapsed >= wait_ms) {
            atomic_store(&w->run, 0);
            return ETIMEDOUT;
        }
        launch_delay(5);
    }
}
#endif
