/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 theghostonline
 *
 * mem8gb_sim.h: a simulated console behind mem8gb.h on the Mac (test/core/test_mem8gb.c).
 *
 * It stands in for what the 14.23 rows of the two vendored tables describe (src/neoenabler/, PROVENANCE.md):
 *   - SceShellCore's image: the BeginAppMount2 call site and the 0x18e8-stack prologue the hook validates, the
 *     import stub, the GOT slot, the wrapper in libkernel_sys with the 0x198-stack prologue, the zero padding
 *     between the two segments where the hook puts its slot;
 *   - the kernel DATA budget container mbd_layout points at: stock extension 0, container id 1, profile 1,
 *     mode 2, available - backing 10.77 GiB (the 14.23 capture), category 0xf000, app id of the game;
 *   - the hook's mailbox in the slot (sim_mail): this is what the real step_shim.S moves on the console. On the
 *     console ShellCore's mount thread runs the shim's instructions; here sim_mount() plays them, following the
 *     same mailbox bytes the controller reads: POST (phase 1, title, category, seq), then command 1 = CLAIM
 *     (HELD: phase 2, gate 1), 3 = release keeping the gate, 2 = release without any write.
 *   - the process list mb_games and shellcore_stop look at: SceShellCore always; an eboot.bin while a test has a
 *     game open.
 *
 * Only the kernel calls the vendored headers make are here; nothing of the glue is simulated. */
#ifndef PORT_MEM8GB_SIM_H
#define PORT_MEM8GB_SIM_H

#define _GNU_SOURCE 1
#include <signal.h>
#include <stdint.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#define SIM_MAIN_BASE 0x10000000ULL
#define SIM_MAIN_SIZE 0x2100000u
#define SIM_LIB_BASE 0x20000000ULL
#define SIM_LIB_SIZE 0x50000u
#define SIM_WRAPPER_OFF 0x40000u
#define SIM_SHELLCORE 42
#define SIM_DATA_BASE 0xffffffffa0000000ULL
/* the PS5's kernel DATA base, as <ps5/kernel.h> exports it; neo_budget_data.h reads MBD_DATA() */
#define KERNEL_ADDRESS_DATA_BASE (intptr_t)SIM_DATA_BASE
/* the PS5's process record (the SDK's struct kinfo_proc fields shellcore_suspend.h reads): the Mac's sysctl.h
 * has its own struct kinfo_proc, so the PS5's goes by another name and the macros give it the SDK's field names */
struct ps5_kinfo_proc { int ki_structsize; pid_t ki_pid; char ki_stat; char ki_comm[20]; };
#define kinfo_proc ps5_kinfo_proc
#undef KERN_PROC_PROC
#define KERN_PROC_PROC 8
#define SIM_CONTAINER 0xffff800000005000ULL
#define SIM_DESCRIPTOR 0xffff800000006000ULL
#define SIM_GAME_APP 0xe00a /* as in the 14.23 capture */

typedef struct { uint64_t mapbase, mapsize, textsize, eh_frame_hdr; } dynlib_obj_t;

static _Alignas(uint64_t) unsigned char sim_main[SIM_MAIN_SIZE], sim_lib[SIM_LIB_SIZE];
static uint32_t *sim_mail;      /* bm.cave + MS_ENABLED, once the hook is in */
static int sim_mount_active;    /* ShellCore's mount thread is inside the shim */
static uint64_t sim_cave;       /* bm.cave */
static unsigned sim_ms_command, sim_ms_phase, sim_ms_gate, sim_ms_active, sim_ms_seq, sim_ms_rseq;
static struct {
    uint32_t fw;            /* the raw firmware word, e.g. 0x14230000 */
    int game_open;          /* an eboot.bin in the process list */
    int shellcore_state;    /* 2 = sleeping, 4 = stopped (SSTOP) */
    int walk_fail_every;    /* every Nth vmem lookup fails (the 14.x tree walk), 0 = never */
    unsigned walk_calls, writes_into_shellcore;
    int fail_write_at;      /* the Nth kernel write fails, 0 = never */
    int page_rights;        /* ShellCore's pages: 7 with ps-patch-system loaded, 5 without; 0 stands for 7 */
    unsigned pauses, close_after; /* mem8gb_pause calls; the game closes at the Nth, 0 = never */
} sim;
static struct {
    uint64_t ext, maximum, container, backing_base, budget, reserved, available, extra, descriptor;
    uint32_t container_id, profile, app_id, category;
    unsigned char mode, flags;
} sim_b;
static uint64_t sim_data_writes, sim_data_reads;

static int sim_in_main(uint64_t a, size_t n, unsigned char **p) {
    if (a < SIM_MAIN_BASE || a - SIM_MAIN_BASE > sizeof sim_main || n > sizeof sim_main - (a - SIM_MAIN_BASE))
        return 0;
    *p = sim_main + (a - SIM_MAIN_BASE);
    return 1;
}
static int sim_in_lib(uint64_t a, size_t n, unsigned char **p) {
    if (a < SIM_LIB_BASE || a - SIM_LIB_BASE > sizeof sim_lib || n > sizeof sim_lib - (a - SIM_LIB_BASE))
        return 0;
    *p = sim_lib + (a - SIM_LIB_BASE);
    return 1;
}

/* --- the kernel calls ---------------------------------------------------------------------------------------- */
static pid_t mem8gb_find_proc(const char *name) { return strcmp(name, "SceShellCore") ? -1 : SIM_SHELLCORE; }
static int mb_games(void) { return sim.game_open ? 1 : 0; }
static uint32_t mem8gb_fw_raw(void) { return sim.fw; }
static uint64_t mem8gb_cycles(void) { return 4800000000ULL; } /* 3 s at 1.6 GHz */

static int kernel_dynlib_obj(pid_t pid, uint32_t handle, dynlib_obj_t *o) {
    if (pid != SIM_SHELLCORE)
        return -1;
    memset(o, 0, sizeof(*o));
    o->mapbase = handle ? SIM_LIB_BASE : SIM_MAIN_BASE;
    o->mapsize = handle ? sizeof sim_lib : sizeof sim_main;
    o->textsize = o->mapsize;
    return 0;
}
static int kernel_dynlib_handle(pid_t pid, const char *s, uint32_t *h) {
    if (pid != SIM_SHELLCORE || strcmp(s, "libkernel_sys.sprx"))
        return -1;
    *h = 1;
    return 0;
}
static intptr_t kernel_dynlib_dlsym(pid_t pid, uint32_t h, const char *name) {
    if (pid != SIM_SHELLCORE || h != 1 || strcmp(name, "sceKernelBeginAppMount2"))
        return 0;
    return (intptr_t)(SIM_LIB_BASE + SIM_WRAPPER_OFF);
}
static int kernel_get_vmem_protection(pid_t pid, intptr_t a, size_t n) {
    unsigned char *p;
    (void)pid;
    if (sim.walk_fail_every && ++sim.walk_calls % (unsigned)sim.walk_fail_every == 0)
        return -1;
    if (n != 0x4000)
        return -1;
    return sim_in_main((uint64_t)a, n, &p) || sim_in_lib((uint64_t)a, n, &p) ? (sim.page_rights ? sim.page_rights : 7) : -1;
}
static int kernel_proc_copyout(pid_t pid, uint64_t a, void *b, size_t n) {
    unsigned char *p;
    if (pid != SIM_SHELLCORE)
        return -1;
    /* the wrapper in libkernel_sys: the GOT points there, so the hook reads it through the same call */
    if (sim_in_lib(a, n, &p)) {
        memcpy(b, p, n);
        return 0;
    }
    if (!sim_in_main(a, n, &p))
        return -1;
    memcpy(b, p, n);
    return 0;
}
static int kernel_proc_copyin(pid_t pid, const void *b, uint64_t a, size_t n) {
    unsigned char *p;
    if (pid != SIM_SHELLCORE || !sim_in_main(a, n, &p))
        return -1;
    if (sim.fail_write_at && (int)++sim.writes_into_shellcore == sim.fail_write_at) {
        memcpy(p, b, n / 2);
        return -1;
    }
    memcpy(p, b, n);
    /* the console's shim is a thread of ShellCore in its POST loop: the moment the controller writes command 1
     * (CLAIM) into the mailbox, the shim has echoed HELD (phase 2, gate 1) before the controller's next look.
     * The same goes for the reply to a reply (command 2 or 3): the shim has left the loop and the gate is as
     * the shim's own code leaves it (finished: gate 0; RUNNING: gate stays until the controller clears it). */
    if (sim_mount_active && sim_mail && n == 4) {
        const uint64_t cmd = sim_cave + sim_ms_command;
        const uint32_t v = *(const uint32_t *)b;
        if ((uint64_t)a == cmd && sim_mail[sim_ms_phase] == 1 && v == 1)
            sim_mail[sim_ms_phase] = 2, sim_mail[sim_ms_gate] = 1; /* HELD echoed */
        else if ((uint64_t)a == cmd && sim_mail[sim_ms_phase] == 1 && v == 2)
            sim_mail[sim_ms_phase] = 5, sim_mail[sim_ms_gate] = 0, sim_mail[sim_ms_active] = 0, sim_mount_active = 0; /* released, no write */
        else if ((uint64_t)a == cmd && sim_mail[sim_ms_phase] == 2 && v == 3)
            sim_mail[sim_ms_phase] = 3, sim_mail[sim_ms_active] = 0, sim_mount_active = 0; /* RUNNING: ShellCore goes on with the budget */
        else if ((uint64_t)a == cmd && sim_mail[sim_ms_phase] == 2 && v == 2)
            sim_mail[sim_ms_phase] = 5, sim_mail[sim_ms_gate] = 0, sim_mail[sim_ms_active] = 0, sim_mount_active = 0;
    }
    return 0;
}
/* the active firmware's row of neo_budget_data.h (the glue includes it before the vendored headers); the sim's
 * kernel DATA follows the same layout the code under test believes */
static struct { uint32_t fw, ext_global, container_ptr, backing_base, container_id, profile, maximum; uint16_t budget_off, reserved_off, available_off, category_off, flags_off, extra_off; } sim_L;
/* the SDK's kernel_copyin / kernel_copyout on the kernel DATA: the fields mbd_read_snapshot and the transaction use */
static int kernel_copyin(const void *from, intptr_t to, size_t n) {
    sim_data_writes++;
    if (n != 1 || (uint64_t)to != SIM_DATA_BASE + sim_L.ext_global + 3)
        return -1;
    sim_b.ext = (sim_b.ext & ~0xff000000ULL) | ((uint64_t)(*(const unsigned char *)from) << 24);
    return 0;
}
static int kernel_copyout(intptr_t from, void *to, size_t n) {
    const uint64_t a = (uint64_t)from;
    sim_data_reads++;
    if (!sim_L.fw)
        return -1;
#define SIM_FIELD(off, f) if (a == SIM_DATA_BASE + sim_L.off && n == sizeof sim_b.f) return memcpy(to, &sim_b.f, n), 0;
    SIM_FIELD(ext_global, ext)
    SIM_FIELD(maximum, maximum)
    SIM_FIELD(container_ptr, container)
    SIM_FIELD(backing_base, backing_base)
    SIM_FIELD(container_id, container_id)
    SIM_FIELD(profile, profile)
#undef SIM_FIELD
    if (a == sim_b.container && n == (size_t)sim_L.flags_off + 1) {
        unsigned char bytes[0x158];
        memset(bytes, 0, sizeof bytes);
        memcpy(bytes + 8, &sim_b.descriptor, 8);
        memcpy(bytes + sim_L.budget_off, &sim_b.budget, 8);
        memcpy(bytes + sim_L.reserved_off, &sim_b.reserved, 8);
        memcpy(bytes + sim_L.available_off, &sim_b.available, 8);
        memcpy(bytes + sim_L.category_off, &sim_b.category, 4);
        memcpy(bytes + sim_L.category_off + 4, &sim_b.app_id, 4);
        if (sim_L.extra_off)
            memcpy(bytes + sim_L.extra_off, &sim_b.extra, 8);
        bytes[sim_L.flags_off] = sim_b.flags;
        return memcpy(to, bytes, n), 0;
    }
    if (a == sim_b.descriptor + 0x58 && n == 1)
        return memcpy(to, &sim_b.mode, 1), 0;
    return -1;
}
/* sysctl reads in mem8gb_dev.h use the SDK's; in the test the proc-name lookup is the only one that matters */
/* (SIGSTOP / SIGCONT in shellcore_suspend.h must not stop this process, the test machine itself) */
#define kill sim_kill
static int sim_kill(pid_t p, int sig) {
    (void)p;
    if (sig == SIGSTOP)
        sim.shellcore_state = 4;
    else if (sig == SIGCONT)
        sim.shellcore_state = 2;
    else
        return -1;
    return 0;
}
static void mem8gb_pause(void) {
    sim.pauses++;
    if (sim.close_after && sim.pauses == sim.close_after) {
        sim.game_open = 0;
        sim_b.container = 0, sim_b.container_id = 0, sim_b.app_id = 0;
    }
}

static int sim_sysctl(int *mib, unsigned n, void *buf, size_t *len, void *oldp, size_t oldlen) {
    struct ps5_kinfo_proc k, *list = buf;
    (void)mib, (void)n, (void)oldp, (void)oldlen;
    memset(&k, 0, sizeof k);
    k.ki_structsize = sizeof k, k.ki_pid = SIM_SHELLCORE;
    k.ki_stat = (char)sim.shellcore_state;
    strcpy(k.ki_comm, "SceShellCore");
    if (!buf) {
        *len = sizeof k * (sim.game_open ? 2u : 1u);
        return 0;
    }
    if (*len < sizeof k * (sim.game_open ? 2u : 1u))
        return -1;
    list[0] = k;
    if (sim.game_open) {
        memset(&list[1], 0, sizeof k);
        list[1].ki_structsize = sizeof k, list[1].ki_pid = 4242, list[1].ki_stat = 3;
        strcpy(list[1].ki_comm, "eboot.bin");
    }
    *len = sizeof k * (sim.game_open ? 2u : 1u);
    return 0;
}
#define sysctl sim_sysctl

/* nothing waits here: the vendored headers' polls see their answer at once */
static unsigned sim_usleep(unsigned u) { (void)u; return 0; }
#define usleep sim_usleep

#endif
