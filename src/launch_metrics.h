/* SPDX-License-Identifier: GPL-3.0-only
 * Passive telemetry for the memory controller. Reuse its existing reads and
 * validation result. Only the worker updates this state until it is joined. */
#ifndef PORT_LAUNCH_METRICS_H
#define PORT_LAUNCH_METRICS_H
static struct {
    unsigned polls, reads, read_errors, disabled, empty, events, last_seq;
    unsigned snapshots, snapshot_errors, expired, refused, blocked;
    unsigned budget_checks;
    unsigned long begin, last_poll, max_gap, max_poll, first_event, budget_at;
    uint64_t actual, expected_max;
    int last_result, budget_match;
} m8_stats;

static unsigned long m8_clock(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (unsigned long)now.tv_sec * 1000UL + (unsigned long)now.tv_nsec / 1000000UL;
}

static int m8_read_event(bm_mailbox *out) {
    int rc = bm_mail(out);
    m8_stats.reads++;
    if (rc) {
        m8_stats.read_errors++;
        return rc;
    }
    if (!out->enabled) m8_stats.disabled++;
    if (!out->seq) m8_stats.empty++;
    m8_stats.expired = out->expired;
    m8_stats.refused = out->refused;
    m8_stats.blocked = out->blocked;
    if (out->seq && out->seq != m8_stats.last_seq) {
        if (!m8_stats.events)
            m8_stats.first_event = m8_clock() - m8_stats.begin;
        m8_stats.events++;
        m8_stats.last_seq = out->seq;
        m8_stats.last_result = out->result;
    }
    return rc;
}
static int m8_read_budget(const mbd_layout *layout, mbd_snapshot *out) {
    int rc = mbd_read_snapshot(layout, out);
    m8_stats.snapshots++;
    if (rc) m8_stats.snapshot_errors++;
    return rc;
}
static int m8_check_budget(const mbd_layout *layout, const mbd_snapshot *s, uint64_t actual) {
    int match = mbd_constructor_budget_valid(layout, s, actual);
    m8_stats.budget_checks++;
    m8_stats.budget_at = m8_clock() - m8_stats.begin;
    m8_stats.actual = actual;
    m8_stats.expected_max = mbd_expected_budget(layout, s);
    m8_stats.budget_match = match;
    return match;
}

/* Exclude the normal one-second gameplay cadence from the startup timing. */
static void m8_record_poll(unsigned long start, int measuring) {
    unsigned long cost = m8_clock() - start;
    if (measuring && m8_stats.polls && start - m8_stats.last_poll > m8_stats.max_gap)
        m8_stats.max_gap = start - m8_stats.last_poll;
    if (measuring && cost > m8_stats.max_poll) m8_stats.max_poll = cost;
    m8_stats.last_poll = start;
    m8_stats.polls++;
}
static void m8_metrics(const char *stage) {
    mem8gb_log_line("metrics stage=%s elapsed_ms=%lu polls=%u reads=%u read_errors=%u disabled=%u empty=%u events=%u first_event_ms=%ld last_rc=%d max_start_gap_ms=%lu max_start_poll_ms=%lu",
                    stage, m8_clock() - m8_stats.begin, m8_stats.polls, m8_stats.reads, m8_stats.read_errors,
                    m8_stats.disabled, m8_stats.empty, m8_stats.events,
                    m8_stats.events ? (long)m8_stats.first_event : -1L, m8_stats.last_result,
                    m8_stats.max_gap, m8_stats.max_poll);
    mem8gb_log_line("metrics stage=%s expired=%u refused=%u blocked=%u budget_reads=%u budget_read_errors=%u budget_checks=%u match=%d",
                    stage, m8_stats.expired, m8_stats.refused, m8_stats.blocked,
                    m8_stats.snapshots, m8_stats.snapshot_errors, m8_stats.budget_checks,
                    m8_stats.budget_checks ? m8_stats.budget_match : -1);
}
#endif
