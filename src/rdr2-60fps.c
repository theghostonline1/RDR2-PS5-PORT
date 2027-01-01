/* rdr2-60fps.c -- RDR2 PS5 PORT's start-up patcher for Red Dead Redemption 2
 * (PS4, v1.32) on a jailbroken PS5.
 *
 * Modified from armanate/rdr2-60fps-runtime-patcher v2.0 (GPL-3.0), December
 * 2026, by theghostonline: 30/60 fps setting, one settings.ini, zero-filled
 * reads checked against the memory map (firmware 14.x), and it stops when
 * something else has patched the game. The original description follows; its
 * scale.txt keys fake4k and 2160p are now checkerboard and render_scale.
 *
 * Rewrite of KurohaXR's autopatch60-oneshot.c (MIT). The patch is Jao's 1.32
 * "Unlock FPS" (eboot+0x05853029: 0f 44 f0 -> 31 f6 90), which the
 * PS-Game-Patch database lists for CUSA03041, CUSA08519 and CUSA08568.
 *
 * What this payload does, and nothing else:
 *   - finds the running game (eboot.bin) and reads its title id and version,
 *   - reads its memory with the SDK's mdbg_* debug calls, and writes the 3
 *     bytes either with mdbg or, on firmware that refuses that (>= 8.40),
 *     through the kernel direct map (see ptwalk.c), so no separate debugger
 *     payload is needed,
 *   - changes those 3 bytes in the RDR2 process only, and only after the 61
 *     bytes around them match the clean 1.32 eboot exactly, then reads back,
 *   - shows system notifications and writes its own log file,
 *   - exits. It does not patch the kernel, touch any other process, stay
 *     resident, or change any file besides its own log and settings file.
 *
 * It also sets the render resolution, from LOG_DIR/settings.ini:
 *   - checkerboard=1: on a 1080p TV the game believes the output is 4K and takes
 *     its own PS4 Pro 4K checkerboard path (1920x2160 rebuilt to 3840x2160);
 *     the PS5 scales the 4K frames to its 1080p output. In the apply step
 *     (0x7865e8), before the node's screen size is copied to the video mode,
 *     a cave sets it to 3840x2160 with checkerboard on; the snap to the TV's
 *     own modes (0xa2512e) is skipped. On a 4K TV this changes nothing.
 *   - native4k=1: at 30 fps the whole 3840x2160 picture instead of checkerboard.
 *     It needs more memory than the game has for its pictures: see room.h.
 *   - render_scale=N (N <= 10, ratios up to 1): the PC Resolution Scale on top of a
 *     4K checkerboard (e.g. 2 = 2/3, a 1440p checkerboard), set in the live
 *     settings node where the apply step copies it (0x786846).
 * Those patches have to land before the game applies its settings (about
 * 1 s after it starts), so the game must start after this payload; when it
 * doesn't, or anything doesn't match, only the 60fps patch is applied. */
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#include "gfx_settings.h"
#include "handoff.h"

#include <sys/sysctl.h>
#ifndef HOST_TEST
#include <sys/syscall.h>
#include <sys/user.h>
#include "ptwalk.h"
#endif

#include <ps5/kernel.h>
#include <ps5/klog.h>
#include <ps5/mdbg.h>
#include "klock.h" /* from here on, one kernel call at a time */
#ifndef HOST_TEST
pthread_mutex_t g_klock = PTHREAD_MUTEX_INITIALIZER;
int g_klock_on;
#endif

#define TOOL_VERSION "1.1.4"

/* process name shown by payload managers (PLDMGR lists processes whose name
 * ends in .elf; the kernel keeps at most 19 characters) */
#define PROC_NAME "rdr2ps5port.elf"

/* ---------------------------------------------------------------- config */

/* Title ids the 1.32 "Unlock FPS" patch is published for (same address). */
static const char *const TITLE_IDS[] = {"CUSA08519", "CUSA03041", "CUSA08568"};
#define WANT_APP_VER "01.32"

#define PATCH_RVA        0x5453029u  /* 0x05853029 - 0x400000 */
#define IMG_BASE_DEFAULT 0x400000u   /* PS4 eboot base; fast path only */

/* 64 bytes of the clean 1.32 eboot around the target (target at +32):
 *   mov eax,[rip+..]; mov edi,[rip+..]; lea esi,[rax-1]; test eax,eax;
 *   cmove esi,eax  <- target;  call ..; test eax,eax; js .. */
static const uint8_t PATCH_CTX[64] = {
    0x89,0x04,0xe9,0x49,0xff,0xc5,0x4d,0x39,0xf5,0x0f,0x82,0xe8,0xfd,0xff,0xff,0x8b,
    0x05,0xb2,0xcf,0xd5,0x03,0x8b,0x3d,0xcc,0xd9,0xd6,0x03,0x8d,0x70,0xff,0x85,0xc0,
    0x0f,0x44,0xf0,0xe8,0x2f,0xad,0x70,0x01,0x85,0xc0,0x0f,0x88,0xac,0x10,0x00,0x00,
    0x44,0x8b,0x05,0x68,0xcf,0xd5,0x03,0x44,0x8b,0x0d,0x65,0xcf,0xd5,0x03,0x48,0x8d
};
#define CTX_OFF   32
#define PATCH_LEN 3
static const uint8_t PATCH_ORIG[PATCH_LEN] = {0x0f, 0x44, 0xf0}; /* cmove esi,eax */
static const uint8_t PATCH_NEW[PATCH_LEN]  = {0x31, 0xf6, 0x90}; /* xor esi,esi; nop */

/* ------------------------------------------------- resolution (see top) */

/* RVAs: address - 0x400000 */
#define RES_SCALE_RVA   0x386846u  /* mov eax,[r12+0x13c]; mov [index],eax */
#define RES_SCALE_LEN   14u
#define RES_RESUME_RVA  0x386854u
#define RES_FAKE_RVA    0x3865e8u  /* mov rax,[r12+0x1bc]; mov [video],rax */
#define RES_FAKE_LEN    15u
#define RES_FAKE_RESUME 0x3865f7u
#define RES_SNAP_RVA    0x62512eu  /* je: keep the snapped size */
#define RES_SNAP_LEN    2u
#define RES_FAKE_CAVE   0x754bf00u /* zero-filled tail of the code mapping */
#define RES_SCALE_CAVE  0x754bf80u
#define RES_TAIL_RVA    0x7548000u /* 0x7948000..0x794c000 must be all zero */
#define RES_TAIL_LEN    0x4000u
#define RES_CAVE_ROOM   128u
#define GFX_CAVE        0x754b000u /* the graphics settings, up to the fake-4K cave */
#define GFX_CAVE_ROOM   0xf00u
#define RES_INDEX_RVA   0x83ec408u /* the scale index the size function reads */
#define RES_VIDEO_RVA   0x91affa8u /* video mode: W, H (from the node) */
#define RES_SIZES_RVA   0x83ec40cu /* base W,H; scaled W,H; final W,H */

/* 64 bytes of the clean 1.32 eboot around each site (site at +32) */
static const uint8_t RES_SCALE_CTX[64] = {
    0xe8,0xf5,0x19,0x06,0x01,0x41,0x83,0xbc,0x24,0xa4,0x01,0x00,0x00,0x00,0x8b,0x15,
    0x4e,0x4e,0x0c,0x08,0xbe,0x01,0x00,0x00,0x00,0x0f,0x94,0x05,0x5a,0xcf,0x3a,0x09,
    0x41,0x8b,0x84,0x24,0x3c,0x01,0x00,0x00,0x89,0x05,0xb4,0x5b,0x06,0x08,0x41,0x8b,
    0x84,0x24,0xd4,0x01,0x00,0x00,0x89,0x05,0x6e,0x97,0xe2,0x08,0xb8,0x03,0x00,0x00
};
static const uint8_t RES_FAKE_CTX[64] = {
    0xab,0xe3,0x08,0xff,0x90,0x18,0x01,0x00,0x00,0x84,0xc0,0x74,0x13,0x48,0x8b,0x05,
    0x04,0xab,0xe3,0x08,0x48,0x8d,0x3d,0xfd,0xaa,0xe3,0x08,0x31,0xf6,0xff,0x50,0x48,
    0x49,0x8b,0x84,0x24,0xbc,0x01,0x00,0x00,0x48,0x89,0x05,0xb1,0x99,0xe2,0x08,0xe8,
    0xd4,0xb2,0xff,0xff,0xc5,0xfa,0x11,0x85,0xc0,0xfe,0xff,0xff,0xe8,0x27,0xb7,0xff
};
static const uint8_t RES_SNAP_CTX[64] = {
    0x98,0x4c,0x01,0x00,0x00,0x48,0x8d,0xb5,0x50,0xff,0xff,0xff,0x48,0x8d,0x84,0x08,
    0x50,0x01,0x00,0x00,0x48,0x0f,0x47,0xf8,0xe8,0x35,0x3f,0xe3,0x04,0x48,0x85,0xc0,
    0x74,0x19,0xc5,0xfa,0x6f,0x00,0xc5,0xf9,0x7e,0xc1,0xc4,0xe3,0x79,0x16,0xc0,0x01,
    0xc4,0xc1,0x7a,0x7f,0x86,0x94,0x00,0x00,0x00,0xeb,0x0e,0x41,0x8b,0x8e,0x94,0x00
};
static const uint8_t RES_SNAP_NEW[2] = {0xeb, 0x19}; /* je -> jmp */

/* the game's ratio tables (0x7220660/0x72206a0), indexed by (index - 1);
 * only ratios up to 1 (1..10) fit the 4K checkerboard buffers */
#define RES_MAX_INDEX 10
static const char *const RATIO_NAME[RES_MAX_INDEX + 1] = {
    "stock", "1/2", "2/3", "3/4", "4/5", "5/6", "7/8", "9/10", "11/12",
    "14/15", "29/30"};
static const uint32_t RATIO_NUM[RES_MAX_INDEX] = {1, 2, 3, 4, 5, 7, 9, 11, 14, 29};
static const uint32_t RATIO_DEN[RES_MAX_INDEX] = {2, 3, 4, 5, 6, 8, 10, 12, 15, 30};

/* overridable only for the host-side tests in test/ */
#ifndef LOG_DIR
#define LOG_DIR  "/data/rdr2-ps5-port"
#endif
#define LOG_PATH LOG_DIR "/port.log"
#define CONF_PATH LOG_DIR "/settings.ini"
#define SESSION_PATH LOG_DIR "/session.txt" /* the game process we patched */

/* where the system keeps each installed title's param.sfo */
#ifndef APPMETA_DIR
#define APPMETA_DIR "/system_data/priv/appmeta"
#endif
#ifndef LOCK_PORT
#define LOCK_PORT 47960 /* loopback UDP port held as a single-instance lock */
#endif

#define POLL_USEC       20000u  /* fast: the resolution patch must beat startup */
#define WAIT_POLLS      30000   /* x 20 ms = 10 min */
#define LIST_TRIES      5       /* process list failures in a row */
#ifndef START_AGAIN
#define START_AGAIN     150     /* polls, 3 s: a start the console refused is asked for again */
#endif
#define START_TRIES     3
#define NAMELESS_POLLS  50      /* 1 s: an app that still has no title id */
#define RESOLVE_TRIES   10      /* x 0.3 s: game memory not ready yet */
#define RESOLVE_USEC    300000u
#define WRITE_TRIES     3
#define WRITE_USEC      200000u
#define RES_RESOLVE_TRIES 300   /* x 10 ms */
#define RES_RESOLVE_USEC  10000u
#define RES_WRITE_USEC    20000u
#ifndef RES_SIZES_POLLS
#define RES_SIZES_POLLS 120     /* x 0.25 s = 30 s for the game to size its render */
#endif
#define RES_SIZES_USEC  250000u
#define LAUNCHER_CLOSES_TRIES 150 /* x 0.2 s = 30 s */
#define LAUNCHER_CLOSES_USEC  200000u
#ifndef ORDER_TRIES
#define ORDER_TRIES     25      /* x 10 ms: the game's code is there by then */
#endif
#ifndef LOOK_TRIES
#define LOOK_TRIES      300     /* x 10 ms: the first look at a new game */
#endif

enum {
    EXIT_OK = 0,
    EXIT_ALREADY_RUNNING = 1,
    /* 2 was "ps5debug-NG not found", no longer possible */
    EXIT_NO_GAME = 3,
    EXIT_BAD_VERSION = 4,
    EXIT_NO_TARGET = 5,
    EXIT_UNEXPECTED = 6,
    EXIT_WRITE_FAIL = 7,
    EXIT_NO_PROC_LIST = 8,
    EXIT_FOREIGN = 9, /* something else has patched the game */
    EXIT_MEMORY = 11, /* memory worker could not safely shut down */
    EXIT_REPLACED = 10, /* Play was pressed again while this one still waited */
};

/* --------------------------------------------------------- notifications */

typedef struct notify_request {
    char useless1[45];
    char message[3075];
} notify_request_t;

int sceKernelSendNotificationRequest(int, notify_request_t *, size_t, int);

/* ----------------------------------------------------------- other apps */

#ifdef HOST_TEST
int title_is_open(const char *titleid);
int title_start(const char *titleid);
#else
typedef struct lnc_param {
    uint32_t size, user, option;
    uint64_t crash_report;
    uint32_t check;
} lnc_param_t;
int sceUserServiceInitialize(void *);
int sceUserServiceGetForegroundUser(int *);
int sceLncUtilGetAppId(const char *titleid);
int sceLncUtilLaunchApp(const char *titleid, const char **argv, lnc_param_t *);

static int title_is_open(const char *titleid) { return sceLncUtilGetAppId(titleid) >= 0; }

static int title_start(const char *titleid) {
    lnc_param_t param = {sizeof(param), 0, 0, 0, 0};
    sceUserServiceInitialize(NULL);
    sceUserServiceGetForegroundUser((int *)&param.user);
    return sceLncUtilLaunchApp(titleid, NULL, &param);
}
#endif

/* ------------------------------------------------------------------- log */

static FILE *g_log;
static struct timespec g_t0;

static unsigned long elapsed_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (unsigned long)((long long)(t.tv_sec - g_t0.tv_sec) * 1000 +
                           (t.tv_nsec - g_t0.tv_nsec) / 1000000);
}

/* fresh log on every launch ("w" truncates) */
static void log_open(void) {
    mkdir(LOG_DIR, 0777);
    g_log = fopen(LOG_PATH, "w");
}

static void logmsg(const char *lvl, const char *fmt, ...) {
    char msg[256];
    unsigned long ms = elapsed_ms();
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    if (g_log) {
        fprintf(g_log, "[%4lu.%03lu] %-4s %s\n", ms / 1000, ms % 1000, lvl, msg);
        fflush(g_log);
        fsync(fileno(g_log));
    }
    klog_printf("[rdr2-ps5-port] %s %s\n", lvl, msg);
}

static void send_notification(const char *prefix, const char *fmt, va_list ap) {
    notify_request_t req;
    memset(&req, 0, sizeof(req));
    strcpy(req.message, prefix);
    vsnprintf(req.message + strlen(req.message),
              sizeof(req.message) - strlen(req.message), fmt, ap);
    logmsg("NOTE", "%s", req.message);
    sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
}

/* "RDR2 Launcher: ..." */
static void notify(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    send_notification("RDR2 Launcher: ", fmt, ap);
    va_end(ap);
}

/* ------------------------------------------------------- single instance */

static int g_lock = -1;

static int lock_instance(void) {
    struct sockaddr_in sa;
    g_lock = socket(AF_INET, SOCK_DGRAM, 0);
    if (g_lock < 0)
        return 0; /* cannot check; carry on */
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(LOCK_PORT);
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(g_lock, (struct sockaddr *)&sa, sizeof(sa))) {
        close(g_lock);
        g_lock = -1;
        return -1;
    }
    return 0;
}

/* Play was pressed again: a copy that is still waiting for the game goes, and this one starts it. One
 * that has the game takes no notice (listen_core in keep.h). */
#define MAKE_WAY "Q"
static void make_way(void) {
    struct sockaddr_in sa;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(LOCK_PORT);
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sendto(fd, MAKE_WAY, 1, 0, (struct sockaddr *)&sa, sizeof(sa));
    close(fd);
}
static int asked_to_go(void) {
    char s[8];
    return g_lock >= 0 && recv(g_lock, s, sizeof(s), MSG_DONTWAIT) == 1 && s[0] == MAKE_WAY[0];
}

/* ---------------------------------------------------------- game access */

struct fg_info {
    uint32_t pid;       /* 0 when no game is running */
    char titleid[16];
    char app_ver[16];   /* "" when param.sfo couldn't be read */
};

#include "proc.h"
#include "order.h"

static int proc_write(uint32_t pid, uint64_t addr, const uint8_t *data,
                      uint32_t len) {
    if (xom_hit(addr, len))
        return -1;
#ifndef HOST_TEST
    /* firmware >= 8.40 refuses the mdbg write for game code, so the DMAP path
     * is tried first there (the same gate ps5debug-NG applies) */
    if ((kernel_get_fw_version() & 0xffff0000u) >= 0x08400000u) {
        int rc = ptwalk_write(pid, addr, data, len);
        if (rc == PTWALK_OK)
            return 0;
        logmsg("WARN", "DMAP write failed (rc %d), trying mdbg", rc);
    }
#endif
    return mdbg_copyin((pid_t)pid, data, (intptr_t)addr, len) ? -1 : 0;
}

/* load address of the game's eboot.bin, from the kernel's module list */
static int eboot_base(uint32_t pid, uint64_t *base) {
    uint32_t handle;
    intptr_t b;
    if (kernel_dynlib_handle((pid_t)pid, "eboot.bin", &handle))
        return -1;
    b = kernel_dynlib_mapbase_addr((pid_t)pid, handle);
    if (b <= 0)
        return -1;
    *base = (uint64_t)b;
    return 0;
}

static uint32_t get32le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* sceKernelGetAppInfo's layout differs between firmwares (on 13.60 the title
 * id is 4 bytes earlier than in the SDK sample), so it's read as raw bytes
 * and searched. Generous size: the call writes about 0x60 bytes. */
#define APP_INFO_LEN 0x100

int sceKernelGetAppInfo(pid_t pid, void *info);

#ifndef HOST_TEST
/* the running game is the process named eboot.bin (one at a time) */
static int find_game(uint32_t *pid, uint8_t info[APP_INFO_LEN]) {
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0};
    size_t size = 0;
    uint8_t *buf, *p;
    if (sysctl(mib, 4, NULL, &size, NULL, 0) || !(buf = malloc(size)))
        return -1;
    if (sysctl(mib, 4, buf, &size, NULL, 0)) {
        free(buf);
        return -1;
    }
    *pid = 0;
    for (p = buf; p < buf + size;) {
        struct kinfo_proc *ki = (struct kinfo_proc *)p;
        if (ki->ki_structsize <= 0)
            break;
        p += ki->ki_structsize;
        if (strncmp(ki->ki_comm, "eboot.bin", 9) || ki->ki_pid <= 0)
            continue;
        memset(info, 0, APP_INFO_LEN);
        if (sceKernelGetAppInfo(ki->ki_pid, info))
            continue;
        *pid = (uint32_t)ki->ki_pid;
        break;
    }
    free(buf);
    return 0;
}
#else
int find_game(uint32_t *pid, uint8_t info[APP_INFO_LEN]); /* test/stub */
#endif

/* first "ABCD12345" (4 capitals + 5 digits) in the app info, or -1 */
static int find_titleid(const uint8_t *info, size_t len, char out[16]) {
    size_t i, k;
    for (i = 0; i + 9 <= len; i++) {
        for (k = 0; k < 9; k++) {
            uint8_t c = info[i + k];
            if (k < 4 ? (c < 'A' || c > 'Z') : (c < '0' || c > '9'))
                break;
        }
        if (k == 9 && (i + 9 == len || info[i + 9] < '0' || info[i + 9] > '9')) {
            memcpy(out, info + i, 9);
            out[9] = 0;
            return 0;
        }
    }
    return -1;
}

/* string value of key in a param.sfo image, or -1 */
static int sfo_get(const uint8_t *sfo, size_t len, const char *key, char *out,
                   size_t outlen) {
    uint32_t keys, data, n, i;
    if (len < 20 || memcmp(sfo, "\0PSF", 4))
        return -1;
    keys = get32le(sfo + 8);
    data = get32le(sfo + 12);
    n = get32le(sfo + 16);
    if (keys > len || data > len || n > (len - 20) / 16)
        return -1;
    for (i = 0; i < n; i++) {
        const uint8_t *e = sfo + 20 + i * 16;
        uint32_t koff = keys + (uint32_t)(e[0] | (e[1] << 8));
        uint32_t dlen = get32le(e + 4), doff = data + get32le(e + 12);
        if (koff >= len || strnlen((const char *)sfo + koff, len - koff) ==
                               len - koff)
            return -1;
        if (strcmp((const char *)sfo + koff, key))
            continue;
        if (doff > len || dlen > len - doff || !dlen || dlen > outlen)
            return -1;
        memcpy(out, sfo + doff, dlen);
        out[dlen - 1] = 0;
        return 0;
    }
    return -1;
}

/* installed version: the higher of APP_VER and VERSION; "" if it isn't installed or can't be read */
static void read_app_ver(const char *titleid, char out[16]) {
    static uint8_t sfo[16384];
    char path[128], a[16] = "", v[16] = "";
    size_t len;
    FILE *f;
    out[0] = 0;
    snprintf(path, sizeof(path), APPMETA_DIR "/%s/param.sfo", titleid);
    if (!(f = fopen(path, "rb")))
        return;
    len = fread(sfo, 1, sizeof(sfo), f);
    fclose(f);
    sfo_get(sfo, len, "APP_VER", a, sizeof(a));
    sfo_get(sfo, len, "VERSION", v, sizeof(v));
    strcpy(out, strcmp(a, v) >= 0 ? a : v);
}

static int fg_app(struct fg_info *fg) {
    uint8_t info[APP_INFO_LEN];
    memset(fg, 0, sizeof(*fg));
    if (find_game(&fg->pid, info))
        return -1;
    if (fg->pid && find_titleid(info, sizeof(info), fg->titleid))
        strcpy(fg->titleid, "?");
    return 0;
}

/* ------------------------------------------------------------ the patch */

static int is_wanted_title(const char *titleid) {
    size_t i;
    for (i = 0; i < sizeof(TITLE_IDS) / sizeof(TITLE_IDS[0]); i++)
        if (!strcmp(titleid, TITLE_IDS[i]))
            return 1;
    return 0;
}

/* context check that skips the 3 target bytes, so an already patched game
 * is still recognised (the original compared all 64 and missed that case) */
static int ctx_matches(const uint8_t ctx[64]) {
    return !memcmp(ctx, PATCH_CTX, CTX_OFF) &&
           !memcmp(ctx + CTX_OFF + PATCH_LEN, PATCH_CTX + CTX_OFF + PATCH_LEN,
                   64 - CTX_OFF - PATCH_LEN);
}

enum site { SITE_OK, SITE_UNREADABLE, SITE_MISMATCH };

static enum site check_site(uint32_t pid, uint64_t target, uint8_t ctx[64]) {
    if (proc_read(pid, target - CTX_OFF, ctx, 64))
        return SITE_UNREADABLE;
    return ctx_matches(ctx) ? SITE_OK : SITE_MISMATCH;
}

/* Find the patch site. Fast path: eboot at 0x400000; fallback: base from the
 * memory map. Retries while the game is still being loaded. Returns 0, or
 * -1 with *mismatch set if the bytes were readable but different. */
static int resolve_target(uint32_t pid, uint64_t *target, uint8_t ctx[64],
                          unsigned *tries, int *mismatch) {
    uint64_t base;
    enum site s;
    *mismatch = 0;
    for (*tries = 1; *tries <= RESOLVE_TRIES; (*tries)++) {
        *target = IMG_BASE_DEFAULT + PATCH_RVA;
        s = check_site(pid, *target, ctx);
        if (s == SITE_OK) {
            logmsg("OK", "patch site verified at 0x%llx (default base, try %u)",
                   (unsigned long long)*target, *tries);
            return 0;
        }
        if (s == SITE_MISMATCH)
            *mismatch = 1;
        if (eboot_base(pid, &base)) {
            logmsg("WARN", "try %u/%u: memory map not readable yet", *tries,
                   RESOLVE_TRIES);
        } else if (base != IMG_BASE_DEFAULT) {
            *target = base + PATCH_RVA;
            s = check_site(pid, *target, ctx);
            if (s == SITE_OK) {
                logmsg("OK", "patch site verified at 0x%llx (base 0x%llx, try %u)",
                       (unsigned long long)*target, (unsigned long long)base,
                       *tries);
                return 0;
            }
            if (s == SITE_MISMATCH)
                *mismatch = 1;
            logmsg("WARN", "try %u/%u: base 0x%llx, bytes %s", *tries,
                   RESOLVE_TRIES, (unsigned long long)base,
                   s == SITE_MISMATCH ? "do not match" : "not readable");
        } else {
            logmsg("WARN", "try %u/%u: base 0x400000, bytes %s", *tries,
                   RESOLVE_TRIES,
                   s == SITE_MISMATCH ? "do not match" : "not readable");
        }
        usleep(RESOLVE_USEC);
    }
    *tries = RESOLVE_TRIES;
    return -1;
}

/* verify -> write -> read back; never writes unless the bytes are original */
static int apply_patch(uint32_t pid, uint64_t target, unsigned *tries) {
    uint8_t cur[PATCH_LEN];
    for (*tries = 1; *tries <= WRITE_TRIES; (*tries)++) {
        if (proc_read(pid, target, cur, PATCH_LEN)) {
            logmsg("WARN", "write try %u/%u: re-read failed", *tries, WRITE_TRIES);
        } else if (!memcmp(cur, PATCH_NEW, PATCH_LEN)) {
            logmsg("OK", "bytes read back as 31 f6 90");
            return 0;
        } else if (memcmp(cur, PATCH_ORIG, PATCH_LEN)) {
            logmsg("FAIL", "bytes changed to %02x %02x %02x, not writing",
                   cur[0], cur[1], cur[2]);
            return -2;
        } else if (proc_write(pid, target, PATCH_NEW, PATCH_LEN)) {
            logmsg("WARN", "write try %u/%u: write rejected", *tries, WRITE_TRIES);
        } else if (proc_read(pid, target, cur, PATCH_LEN)) {
            logmsg("WARN", "write try %u/%u: read-back failed", *tries, WRITE_TRIES);
        } else if (!memcmp(cur, PATCH_NEW, PATCH_LEN)) {
            logmsg("OK", "wrote 31 f6 90 and read it back (try %u)", *tries);
            return 0;
        } else {
            logmsg("WARN", "write try %u/%u: read back %02x %02x %02x", *tries,
                   WRITE_TRIES, cur[0], cur[1], cur[2]);
        }
        usleep(WRITE_USEC);
    }
    *tries = WRITE_TRIES;
    return -1;
}

/* Keeps the frames in order on the graphics chip (order.h): the code first, then the call to it. 0 when
 * it's in. Without it the game runs, but can freeze at 60 fps. */
static int order_patch(uint32_t pid) {
    uint8_t code[ORDER_LEN], call[ORDER_CALL], cur[64], cave[ORDER_LEN];
    uint64_t base = 0;
    unsigned t, other = 0;
    int found = 0;
    order_build(code, call);
    for (t = 0; t < ORDER_TRIES && !found && other < 6; t++) {
        for (int k = 0; k < 2 && !found; k++) {
            base = IMG_BASE_DEFAULT;
            if (k && (eboot_base(pid, &base) || base == IMG_BASE_DEFAULT))
                break;
            if (proc_read(pid, base + ORDER_RVA - CTX_OFF, cur, 64))
                continue;
            found = !memcmp(cur, ORDER_CTX, CTX_OFF) &&
                    !memcmp(cur + CTX_OFF + ORDER_CALL, ORDER_CTX + CTX_OFF + ORDER_CALL, 64 - CTX_OFF - ORDER_CALL);
            other += !found;
        }
        if (!found)
            usleep(RES_RESOLVE_USEC);
    }
    if (!found || proc_read(pid, base + ORDER_CAVE, cave, ORDER_LEN)) {
        logmsg("WARN", "frame order: the game's code isn't what 1.32 has there, so 60 fps can freeze");
        return -1;
    }
    if (!memcmp(cur + CTX_OFF, call, ORDER_CALL) && !memcmp(cave, code, ORDER_LEN)) {
        logmsg("OK", "frame order: already in");
        return 0;
    }
    if (memcmp(cur + CTX_OFF, ORDER_CTX + CTX_OFF, ORDER_CALL) || !all_zero(cave, ORDER_LEN)) {
        logmsg("WARN", "frame order: something else is in its place, so 60 fps can freeze");
        return -1;
    }
    /* only the distance in the call changes, in one write */
    for (t = 0; t < WRITE_TRIES; t++) {
        if (!proc_write(pid, base + ORDER_CAVE, code, ORDER_LEN) && !proc_read(pid, base + ORDER_CAVE, cave, ORDER_LEN) &&
            !memcmp(cave, code, ORDER_LEN) && !proc_write(pid, base + ORDER_RVA + 1, call + 1, 4) &&
            !proc_read(pid, base + ORDER_RVA, cur, ORDER_CALL) && !memcmp(cur, call, ORDER_CALL)) {
            logmsg("OK", "frame order: %u bytes at 0x%llx, called from 0x%llx", ORDER_LEN,
                   (unsigned long long)(base + ORDER_CAVE), (unsigned long long)(base + ORDER_RVA));
            return 0;
        }
        usleep(RES_WRITE_USEC);
    }
    logmsg("WARN", "frame order: couldn't be written, so 60 fps can freeze");
    return -1;
}

/* ------------------------------------------------------------ resolution */

static int g_fps = 30;       /* 30 = quality, 60 = performance, 0 = quality without a limit */
static int g_readout;        /* the numbers on the screen: core/readout.h's READ_* */
static int g_mem8gb;         /* experimental: 8 GiB memory for this game (mem8gb.h); 0 = off, the default */
static int g_fake4k = 1;     /* game believes the TV is 4K (1080p TVs) */
static int g_scale_2160 = 0; /* PC Resolution Scale index for 4K */
static int g_native4k = 1;   /* the full 4K picture: 0 never, 1 unless it's 60 fps, 2 always */

/* The game's own graphics settings (gfx_settings.h): what to set each to. */
enum { GFX_L, GFX_I, GFX_B, GFX_F };
enum { GFX_STOCK, GFX_QUALITY, GFX_ULTRA };
#define GFX_ROW(n, o, t, lo, hi, q, u) {#n, o, GFX_##t, lo, hi, {KEEP, q, u}},
static const struct {
    const char *name;
    uint32_t off;
    int type;
    float lo, hi, preset[3];
} GFX_ROWS[] = {GFX_SETTINGS(GFX_ROW)};
#define GFX_COUNT (sizeof(GFX_ROWS) / sizeof(GFX_ROWS[0]))
static float g_gfx[GFX_COUNT];
static int g_gfx_own[GFX_COUNT]; /* the player's own value, which may also be lower than the game's */
static unsigned g_gfx_count;     /* how many of them we set */
static int g_gfx_preset;
static const char *const GFX_NAME[] = {"stock", "quality", "ultra"};

static const char DEFAULT_SETTINGS[] =
    "# RDR2 PS5 PORT. Changes take effect the next time the game starts.\n"
    "# fps: 30 = quality mode, 60 = performance mode, 0 = quality mode without a limit\n"
    "# (about 40 fps, less even than 30: the TV shows 60 pictures a second)\n"
    "fps=30\n"
    "# checkerboard: 1 = 4K checkerboard on a 1080p TV too (1920x2160 rebuilt\n"
    "# to 3840x2160). A 4K TV always gets it.\n"
    "checkerboard=1\n"
    "# native4k: 1 = the whole 3840x2160 picture in quality mode instead of checkerboard,\n"
    "# 2 = at 60 too (it won't hold 60), 0 = never\n"
    "native4k=1\n"
    "# render_scale: 0 = full, or a lighter picture for a steadier 60:\n"
    "#  3 = 3/4 (2880x1620), 2 = 2/3 (2560x1440), 1 = 1/2 (1920x1080)\n"
    "render_scale=0\n"
    "# graphics: auto = quality at 60 fps and ultra otherwise, or pick one:\n"
    "#  stock, quality, ultra (everything at its highest)\n"
    "# A setting of its own wins over the preset, with the PC version's names:\n"
    "#  shadowQuality=3   (0 low, 1 medium, 2 high, 3 ultra)\n"
    "#  anisotropicFiltering=16\n"
    "#  grassLod=2.25\n"
    "graphics=auto\n"
    "# triggers: the DualSense's adaptive triggers, 0 = off to 100\n"
    "triggers=100\n"
    "# light_bar: 1 = health, Dead Eye and the law on the light bar\n"
    "light_bar=1\n"
    "# dualsense_buttons: 1 = a DualSense's Options, touchpad and name in the game\n"
    "dualsense_buttons=1\n"
    "# menu: 1 = the trainer menu in story mode. Hold R3 and press Right on the D-pad.\n"
    "# 0 = off, and nothing you set in it is used\n"
    "menu=1\n"
    "# mem8gb: 1 = experimental: 8 GiB of memory for this game instead of a PS4's 5.25.\n"
    "# Needs ps-patch-system, loaded first. Firmware 5.50 to 13.60, 14.23 and 14.42.\n"
    "# It writes to the console's kernel and could freeze it: leave it off unless you mean to try it\n"
    "mem8gb=0\n"
    "# stats: numbers on the screen. 1 = frame rate, 2 = and where you are,\n"
    "# 3 = frame rate, the slowest 1%, heat, clocks, fan, power and memory\n"
    "stats=0\n"
    "# mods: 1 = use the files in the mods folder instead of the game's own\n"
    "mods=1\n"
    "# tile: 1 = the launcher wears the game's artwork and gives the game a PS5 tile of its own\n"
    "tile=1\n"
    "# tiles on the home screen: 0 = the PS4 game, its PS5 tile and the launcher, 1 = without the\n"
    "# PS4 game's, 2 = only the PS5 tile (hold Triangle while it opens for the launcher).\n"
    "# The PS4 game's is there while you play, to go back to the game.\n"
    "# Go back to 0 before you remove the port.\n"
    "tiles=0\n"
    "# words: 1 = your own words from words.txt in the game's texts, 2 = also list the game's in texts.txt\n"
    "words=1\n";
#include "keep.h"
#include "mem8gb.h"
static int g_triggers = 100, g_light_bar = 1, g_menu = 1, g_buttons = 1, g_report;
static int g_mods = 1, g_list_files; /* the player's own files; a list of what the game opens */
static int g_words = 1, g_list_texts; /* their own words; a list of the game's */
static char g_options[KEPT], g_favourites[KEPT], g_places[KEPT]; /* what the menu in the game kept */

/* the number after "key=", or -1 when the line is another key or no number */
static int setting(const char *line, const char *key) {
    size_t n = strlen(key);
    char *end;
    long v;
    if (strncmp(line, key, n) || line[n] != '=')
        return -1;
    v = strtol(line + n + 1, &end, 10);
    if (end == line + n + 1 || v < 0 || v > 1000)
        return -1;
    return (int)v;
}

/* "name=value" for one of the game's own settings: 1 when it was one (used or refused) */
static int gfx_setting(const char *line, float own[GFX_COUNT]) {
    unsigned i;
    for (i = 0; i < GFX_COUNT; i++) {
        size_t n = strlen(GFX_ROWS[i].name);
        char *end;
        float v;
        if (strncmp(line, GFX_ROWS[i].name, n) || line[n] != '=')
            continue;
        v = strtof(line + n + 1, &end);
        if (end == line + n + 1 || !(v >= GFX_ROWS[i].lo && v <= GFX_ROWS[i].hi) ||
            (GFX_ROWS[i].type != GFX_F && v != (float)(int)v))
            logmsg("WARN", "ignoring %.60s (%g to %g)", GFX_ROWS[i].name,
                   (double)GFX_ROWS[i].lo, (double)GFX_ROWS[i].hi);
        else
            own[i] = v;
        return 1;
    }
    return 0;
}

/* Filled in by the launcher (handoff.h); volatile, or the compiler would trust
 * the empty one it sees here. */
static volatile handoff g_handoff = {.mark = HANDOFF_MARK};

/* The launcher's settings become settings.ini: whole, or not at all. */
static void take_settings(void) {
    static char text[sizeof(g_handoff.settings)];
    size_t n = 0;
    int ok;
    FILE *f;
    while (n < sizeof(text) - 1 && (text[n] = g_handoff.settings[n]))
        n++;
    if (!n)
        return;
    f = fopen(CONF_PATH ".new", "w");
    ok = f && fwrite(text, 1, n, f) == n;
    if (f && fclose(f))
        ok = 0;
    if (!ok || rename(CONF_PATH ".new", CONF_PATH))
        logmsg("WARN", "couldn't save the launcher's settings (%s)", strerror(errno));
    else
        logmsg("INFO", "settings from the launcher");
}

/* Reads settings.ini; writes the defaults if there is none yet, so there is
 * something to edit. A value that makes no sense leaves the default. */
static void load_settings(void) {
    static char line[KEPT + 64];
    float own[GFX_COUNT];
    int v, preset = -1; /* -1 = auto */
    unsigned i;
    FILE *f = fopen(CONF_PATH, "r");
    for (i = 0; i < GFX_COUNT; i++)
        own[i] = KEEP;
    if (!f) {
        f = fopen(CONF_PATH, "w");
        if (f) {
            fputs(DEFAULT_SETTINGS, f);
            fclose(f);
            logmsg("INFO", "wrote default settings to %s", CONF_PATH);
        }
    }
    while (f && fgets(line, sizeof(line), f)) {
        if ((v = setting(line, "fps")) >= 0) {
            if (!v || v == 30 || v == 60)
                g_fps = v;
            else
                logmsg("WARN", "ignoring fps=%d (30, 60, or 0 for no limit)", v);
        } else if ((v = setting(line, "mem8gb")) >= 0) {
            g_mem8gb = v != 0;
        } else if ((v = setting(line, "stats")) >= 0) {
            if (v <= 3)
                g_readout = v;
            else
                logmsg("WARN", "ignoring stats=%d (0 to 3)", v);
        } else if ((v = setting(line, "checkerboard")) >= 0) {
            g_fake4k = v != 0;
        } else if ((v = setting(line, "native4k")) >= 0) {
            if (v <= 2)
                g_native4k = v;
            else
                logmsg("WARN", "ignoring native4k=%d (0 to 2)", v);
        } else if ((v = setting(line, "render_scale")) >= 0) {
            if (v <= RES_MAX_INDEX)
                g_scale_2160 = v;
            else
                logmsg("WARN", "ignoring render_scale=%d (0..%d: more than full "
                       "size corrupts the image)", v, RES_MAX_INDEX);
        } else if ((v = setting(line, "triggers")) >= 0) {
            g_triggers = v > 100 ? 100 : v;
        } else if ((v = setting(line, "light_bar")) >= 0) {
            g_light_bar = v != 0;
        } else if ((v = setting(line, "dualsense_buttons")) >= 0) {
            g_buttons = v != 0;
        } else if ((v = setting(line, "menu")) >= 0) {
            g_menu = v != 0;
        } else if ((v = setting(line, "report")) >= 0) {
            g_report = v != 0;
        } else if ((v = setting(line, "mods")) >= 0) {
            g_mods = v != 0;
        } else if ((v = setting(line, "list_files")) >= 0) {
            g_list_files = v != 0;
        } else if ((v = setting(line, "words")) >= 0) {
            g_words = v != 0, g_list_texts = v == 2;
        } else if (!strncmp(line, "options=", 8)) {
            keep_code(g_options, line + 8);
        } else if (!strncmp(line, "favourites=", 11)) {
            keep_code(g_favourites, line + 11);
        } else if (!strncmp(line, "places=", 7)) {
            keep_code(g_places, line + 7);
        } else if (!strncmp(line, "graphics=", 9)) {
            for (v = GFX_STOCK; v <= GFX_ULTRA; v++)
                if (!strncmp(line + 9, GFX_NAME[v], strlen(GFX_NAME[v])))
                    break;
            if (v <= GFX_ULTRA)
                preset = v;
            else if (strncmp(line + 9, "auto", 4))
                logmsg("WARN", "graphics is auto, stock, quality or ultra");
        } else {
            gfx_setting(line, own);
        }
    }
    if (f)
        fclose(f);
    if (preset < 0)
        preset = g_fps == 60 ? GFX_QUALITY : GFX_ULTRA;
    g_gfx_preset = preset;
    for (i = 0; i < GFX_COUNT; i++) {
        g_gfx_own[i] = own[i] >= 0;
        g_gfx[i] = g_gfx_own[i] ? own[i] : GFX_ROWS[i].preset[preset];
        g_gfx_count += g_gfx[i] >= 0;
    }
}

static void put32le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void hexstr(const uint8_t *p, uint32_t n, char *out, size_t outlen) {
    uint32_t i;
    out[0] = 0;
    for (i = 0; i < n && (i + 1) * 3 < outlen; i++)
        snprintf(out + i * 3, outlen - i * 3, "%02x%s", p[i], i + 1 < n ? " " : "");
}

/* mov dword [r12 + disp32], imm32 */
static uint32_t emit_r12_set(uint8_t *out, uint32_t n, uint32_t disp, uint32_t v) {
    out[n++] = 0x41;
    out[n++] = 0xc7;
    out[n++] = 0x84;
    out[n++] = 0x24;
    put32le(out + n, disp);
    put32le(out + n + 4, v);
    return n + 8;
}

static int res_write(uint32_t pid, uint64_t addr, const uint8_t *data, uint32_t len, const char *what);
#include "room.h"

/* The fake-4K cave, from the apply step's copy of the node's screen size
 * (r12 = the live settings node):
 *   cmp dword [r12+0x1c0], 1080; jne copy
 *   mov dword [r12+0x1bc], 3840; mov dword [r12+0x1c0], 2160
 *   mov byte [r12+0xe9], 1                         ; checkerboard on
 *   mov dword [r12+0x1a4], 0                       ; no MSAA, as on a 4K TV
 *   copy: mov rax, [r12+0x1bc]; mov [rip -> video mode], rax   ; the original
 *   jmp resume
 * Without fake 4K only the last three. When the picture gets memory of its own, core/room.c does all of
 * that and this only calls it (the code that was here follows a call, so nothing is kept in registers):
 *   mov rdi, r12; call room_picture
 * Returns its length (79, 20 or 28). */
static uint32_t build_fake_cave(uint64_t base, uint8_t out[RES_CAVE_ROOM], int room) {
    static const uint8_t cmp[8] = {0x41, 0x81, 0xbc, 0x24, 0xc0, 0x01, 0x00, 0x00};
    static const uint8_t cb[9] = {0x41, 0xc6, 0x84, 0x24, 0xe9, 0x00, 0x00, 0x00, 0x01};
    static const uint8_t ld[8] = {0x49, 0x8b, 0x84, 0x24, 0xbc, 0x01, 0x00, 0x00};
    uint64_t cave = base + RES_FAKE_CAVE;
    uint32_t n = 0, jne_at;
    if (room) {
        static const uint8_t mov[4] = {0x4c, 0x89, 0xe7, 0xe8};
        memcpy(out, mov, sizeof(mov));
        put32le(out + 4, (uint32_t)(int32_t)((base + ROOM_PICTURE) - (cave + 8)));
        n = 8;
    } else if (g_fake4k) {
        memcpy(out, cmp, sizeof(cmp)); /* cmp dword [r12 + 0x1c0], 1080 */
        put32le(out + 8, 1080);
        n = 12;
        out[n++] = 0x75; /* jne copy */
        jne_at = n++;
        n = emit_r12_set(out, n, 0x1bc, 3840);
        n = emit_r12_set(out, n, 0x1c0, 2160);
        memcpy(out + n, cb, sizeof(cb));
        n += sizeof(cb);
        n = emit_r12_set(out, n, 0x1a4, 0);
        out[jne_at] = (uint8_t)(n - (jne_at + 1));
    }
    memcpy(out + n, ld, sizeof(ld)); /* mov rax, [r12 + 0x1bc] */
    n += 8;
    out[n++] = 0x48; /* mov [rip + d], rax */
    out[n++] = 0x89;
    out[n++] = 0x05;
    put32le(out + n, (uint32_t)(int32_t)((base + RES_VIDEO_RVA) - (cave + n + 4)));
    n += 4;
    out[n++] = 0xe9; /* jmp resume */
    put32le(out + n, (uint32_t)(int32_t)((base + RES_FAKE_RESUME) - (cave + n + 4)));
    n += 4;
    return n;
}

/* The graphics cave: each setting we change stored in the live node (r12), before the apply step
 * reads any of them, then on to the fake-4K cave for the code that was there.
 *
 * By then the node holds what the game picked for this console and TV, and a PS4 Pro has several of
 * them at ultra already. A preset only raises them:
 *   cmp dword [r12+off], value; jae next; mov dword [r12+off], value; next:
 * (as whole numbers, which orders fractions above 0 the same way). The switches only go on. */
static uint32_t build_gfx_cave(uint64_t base, uint8_t out[GFX_CAVE_ROOM]) {
    uint32_t n = 0, v;
    unsigned i;
    _Static_assert(GFX_COUNT * 26 + 5 <= GFX_CAVE_ROOM, "the graphics cave is full");
    for (i = 0; i < GFX_COUNT; i++) {
        if (g_gfx[i] < 0)
            continue;
        if (GFX_ROWS[i].type == GFX_B) { /* mov byte [r12 + disp32], imm8 */
            static const uint8_t set[4] = {0x41, 0xc6, 0x84, 0x24};
            memcpy(out + n, set, sizeof(set));
            put32le(out + n + 4, GFX_ROWS[i].off);
            out[n + 8] = g_gfx[i] > 0;
            n += 9;
            continue;
        }
        if (GFX_ROWS[i].type == GFX_F)
            memcpy(&v, &g_gfx[i], sizeof(v));
        else
            v = (uint32_t)g_gfx[i];
        if (!g_gfx_own[i]) {
            static const uint8_t cmp[4] = {0x41, 0x81, 0xbc, 0x24};
            memcpy(out + n, cmp, sizeof(cmp));
            put32le(out + n + 4, GFX_ROWS[i].off);
            put32le(out + n + 8, v);
            out[n + 12] = 0x73; /* jae, over the 12 bytes of the mov */
            out[n + 13] = 12;
            n += 14;
        }
        n = emit_r12_set(out, n, GFX_ROWS[i].off, v);
    }
    out[n++] = 0xe9; /* jmp fake-4K cave */
    put32le(out + n, (uint32_t)(int32_t)((base + RES_FAKE_CAVE) -
                                         (base + GFX_CAVE + n + 4)));
    return n + 4;
}

/* The scale cave, from the apply step's copy of scalingMode (r12 = the node,
 * whose screen height is 2160 by then on a 4K or faked-4K TV):
 *   cmp dword [r12+0x1c0], 2159; jbe done
 *   mov dword [r12+0x13c], <2160p setting>
 *   done: mov eax, [r12+0x13c]; mov [rip -> index], eax   ; the original
 *   jmp resume
 * Returns its length (43). */
static uint32_t build_scale_cave(uint64_t base, uint8_t out[RES_CAVE_ROOM]) {
    static const uint8_t cmp[8] = {0x41, 0x81, 0xbc, 0x24, 0xc0, 0x01, 0x00, 0x00};
    static const uint8_t ld[8] = {0x41, 0x8b, 0x84, 0x24, 0x3c, 0x01, 0x00, 0x00};
    uint64_t cave = base + RES_SCALE_CAVE;
    uint32_t n, jbe_at;
    memcpy(out, cmp, sizeof(cmp)); /* cmp dword [r12 + 0x1c0], 2159 */
    put32le(out + 8, 2159);
    n = 12;
    out[n++] = 0x76; /* jbe done */
    jbe_at = n++;
    n = emit_r12_set(out, n, 0x13c, (uint32_t)g_scale_2160);
    out[jbe_at] = (uint8_t)(n - (jbe_at + 1));
    memcpy(out + n, ld, sizeof(ld)); /* mov eax, [r12 + 0x13c] */
    n += 8;
    out[n++] = 0x89; /* mov [rip + d], eax */
    out[n++] = 0x05;
    put32le(out + n, (uint32_t)(int32_t)((base + RES_INDEX_RVA) - (cave + n + 4)));
    n += 4;
    out[n++] = 0xe9; /* jmp resume */
    put32le(out + n, (uint32_t)(int32_t)((base + RES_RESUME_RVA) - (cave + n + 4)));
    n += 4;
    return n;
}

/* jmp <cave>; nop x (len - 5) */
static void build_jmp(uint64_t site, uint64_t cave, uint8_t *out, uint32_t len) {
    out[0] = 0xe9;
    put32le(out + 1, (uint32_t)(int32_t)(cave - (site + 5)));
    memset(out + 5, 0x90, len - 5);
}

/* One place the resolution patch changes: 64 bytes of clean code around it
 * (site at +32) and what goes there when it's on. */
struct res_site {
    const char *name;
    uint32_t rva, len;
    const uint8_t *ctx;
    int on;
    uint8_t want[16];
    uint8_t cur[64];
};

enum { RS_SNAP, RS_FAKE, RS_SCALE, RS_COUNT }; /* also the write order */

/* How much of the game's main memory the picture gets, 0 for none. render_scale makes no difference: most
 * targets are as large as before with it. */
static uint64_t room_bytes(int *full) {
    static const struct { uint16_t off; uint8_t from; } LARGER[] = {{0x174, 1}, {0x178, 1}, {0x0f8, 2}, {0x0fc, 2}};
    uint64_t larger = 0, shadows = 0;
    unsigned i, k;
    *full = g_native4k > (g_fps == 60);
    for (i = 0; i < GFX_COUNT; i++) {
        if (GFX_ROWS[i].off == 0x16c && g_gfx[i] >= 3)
            shadows = ROOM_SHADOWS;
        for (k = 0; k < sizeof(LARGER) / sizeof(LARGER[0]); k++)
            if (GFX_ROWS[i].off == LARGER[k].off && g_gfx[i] >= LARGER[k].from)
                larger = ROOM_LARGER;
    }
    return (*full ? ROOM_FULL : 0) + larger + shadows;
}

static void res_sites(struct res_site s[RS_COUNT], uint64_t base, int room) {
    memset(s, 0, sizeof(struct res_site) * RS_COUNT);
    s[RS_SNAP] = (struct res_site){"mode snap", RES_SNAP_RVA, RES_SNAP_LEN,
                                   RES_SNAP_CTX, g_fake4k, {0}, {0}};
    memcpy(s[RS_SNAP].want, RES_SNAP_NEW, RES_SNAP_LEN);
    s[RS_FAKE] = (struct res_site){"fake 4K", RES_FAKE_RVA, RES_FAKE_LEN,
                                   RES_FAKE_CTX, g_fake4k || g_gfx_count || room, {0}, {0}};
    build_jmp(base + RES_FAKE_RVA,
              base + (g_gfx_count ? GFX_CAVE : RES_FAKE_CAVE), s[RS_FAKE].want,
              RES_FAKE_LEN);
    s[RS_SCALE] = (struct res_site){"scale", RES_SCALE_RVA, RES_SCALE_LEN,
                                    RES_SCALE_CTX, g_scale_2160 != 0, {0}, {0}};
    build_jmp(base + RES_SCALE_RVA, base + RES_SCALE_CAVE, s[RS_SCALE].want,
              RES_SCALE_LEN);
}

/* the 64 bytes match the clean code, ignoring the site */
static int res_ctx_ok(const struct res_site *s) {
    return !memcmp(s->cur, s->ctx, CTX_OFF) &&
           !memcmp(s->cur + CTX_OFF + s->len, s->ctx + CTX_OFF + s->len,
                   64 - CTX_OFF - s->len);
}

/* write -> read back, a few tries */
static int res_write(uint32_t pid, uint64_t addr, const uint8_t *data,
                     uint32_t len, const char *what) {
    uint8_t cur[GFX_CAVE_ROOM];
    unsigned t;
    for (t = 1; t <= WRITE_TRIES; t++) {
        if (proc_write(pid, addr, data, len))
            logmsg("WARN", "%s: write try %u/%u rejected", what, t, WRITE_TRIES);
        else if (proc_read(pid, addr, cur, len))
            logmsg("WARN", "%s: read-back try %u/%u failed", what, t, WRITE_TRIES);
        else if (!memcmp(cur, data, len))
            return 0;
        else
            logmsg("WARN", "%s: read back different bytes (try %u)", what, t);
        usleep(RES_WRITE_USEC);
    }
    return -1;
}

static int read_sizes(uint32_t pid, uint64_t base, uint32_t sz[6]) {
    uint8_t b[24];
    unsigned i;
    if (proc_read(pid, base + RES_SIZES_RVA, b, sizeof(b)))
        return -1;
    for (i = 0; i < 6; i++)
        sz[i] = get32le(b + i * 4);
    return 0;
}

/* the eboot's load address, recognised by the scale site's context; retries
 * briefly while the game is being mapped */
static int res_base(uint32_t pid, uint64_t *base) {
    uint8_t cur[64];
    uint64_t b;
    unsigned t;
    for (t = 0; t < RES_RESOLVE_TRIES; t++) {
        b = IMG_BASE_DEFAULT;
        if (!proc_read(pid, b + RES_SCALE_RVA - CTX_OFF, cur, 64) &&
            !memcmp(cur, RES_SCALE_CTX, CTX_OFF)) {
            *base = b;
            return 0;
        }
        if (!eboot_base(pid, &b) && b != IMG_BASE_DEFAULT &&
            !proc_read(pid, b + RES_SCALE_RVA - CTX_OFF, cur, 64) &&
            !memcmp(cur, RES_SCALE_CTX, CTX_OFF)) {
            *base = b;
            return 0;
        }
        usleep(RES_RESOLVE_USEC);
    }
    return -1;
}

enum res { RES_OFF, RES_PATCHED, RES_ALREADY, RES_SKIPPED };
static enum res g_res = RES_OFF;
static int g_room; /* room.h is in the game */

/* Patches the resolution, or explains in a notification why it didn't.
 * Never touches the game unless every site and the caves check out. */
static enum res res_patch(uint32_t pid, uint64_t *base_out) {
    static uint8_t tail[RES_TAIL_LEN], gcave[GFX_CAVE_ROOM];
    struct res_site st[RS_COUNT];
    uint8_t fcave[RES_CAVE_ROOM], scave[RES_CAVE_ROOM];
    char hex[RES_CAVE_ROOM * 3 + 1];
    uint32_t flen = 0, slen = 0, glen = 0, sz[6], video;
    uint64_t base, bytes;
    unsigned i;
    int all_ours = 1, all_clean = 1, full;

    if (res_base(pid, &base)) {
        notify("resolution: game code not found, frame rate only.");
        return RES_SKIPPED;
    }
    *base_out = base;
    bytes = room_bytes(&full);
    res_sites(st, base, bytes != 0);
    if (st[RS_FAKE].on)
        flen = build_fake_cave(base, fcave, bytes != 0);
    if (st[RS_SCALE].on)
        slen = build_scale_cave(base, scave);
    if (g_gfx_count)
        glen = build_gfx_cave(base, gcave);
    if (proc_read(pid, base + RES_TAIL_RVA, tail, RES_TAIL_LEN)) {
        notify("resolution: couldn't read the game code, frame rate only.");
        return RES_SKIPPED;
    }
    for (i = 0; i < RS_COUNT; i++) {
        struct res_site *s = &st[i];
        int clean, ours;
        if (proc_read(pid, base + s->rva - CTX_OFF, s->cur, 64) || !res_ctx_ok(s)) {
            notify("resolution: game code doesn't match v1.32 (%s), frame rate only.",
                   s->name);
            return RES_SKIPPED;
        }
        clean = !memcmp(s->cur + CTX_OFF, s->ctx + CTX_OFF, s->len);
        ours = !memcmp(s->cur + CTX_OFF, s->want, s->len);
        if (!clean && !ours) {
            hexstr(s->cur + CTX_OFF, s->len, hex, sizeof(hex));
            logmsg("WARN", "%s site: %s", s->name, hex);
            notify("resolution: unexpected code (%s), frame rate only.", s->name);
            return RES_SKIPPED;
        }
        all_clean &= clean;
        if (s->on ? !ours : !clean)
            all_ours = 0;
    }
    if (flen && memcmp(tail + (RES_FAKE_CAVE - RES_TAIL_RVA), fcave, flen))
        all_ours = 0;
    if (slen && memcmp(tail + (RES_SCALE_CAVE - RES_TAIL_RVA), scave, slen))
        all_ours = 0;
    if (glen && memcmp(tail + (GFX_CAVE - RES_TAIL_RVA), gcave, glen))
        all_ours = 0;
    if (bytes && all_ours && !all_clean && (memcmp(tail + (ROOM_CAVE - RES_TAIL_RVA), ROOM_CODE, ROOM_LEN) || room_in(pid, base) != 1))
        all_ours = 0;
    if (!all_clean) {
        g_room = bytes != 0;
        if (all_ours)
            return RES_ALREADY;
        notify("resolution: patched with other settings. Restart RDR2 for them; "
               "frame rate only.");
        return RES_SKIPPED;
    }
    if (!all_zero(tail, RES_TAIL_LEN)) {
        notify("resolution: the end of the game code isn't empty, frame rate only.");
        return RES_SKIPPED;
    }
    /* too late? the apply step writes the video mode, the size function the
     * sizes; after either, the game has its resolution */
    if (read_sizes(pid, base, sz) || proc_read(pid, base + RES_VIDEO_RVA,
                                               (uint8_t *)&video, 4) ||
        !all_zero((const uint8_t *)sz, sizeof(sz)) || video) {
        notify("resolution: RDR2 already set it. Load this before starting "
               "RDR2 for 4K; frame rate only.");
        return RES_SKIPPED;
    }

    /* the memory for the picture; without it, the picture as it was before there was room.h */
    g_room = bytes && !room_put(pid, base, bytes, g_fake4k, full);
    if (bytes && !g_room) {
        res_sites(st, base, 0);
        flen = st[RS_FAKE].on ? build_fake_cave(base, fcave, 0) : 0;
    }
    /* caves first, then the snap, then the jumps that reach the caves */
    if (glen) {
        for (i = 0; i < GFX_COUNT; i++)
            if (g_gfx[i] >= 0)
                logmsg("INFO", "graphics: %s = %g", GFX_ROWS[i].name, (double)g_gfx[i]);
        if (res_write(pid, base + GFX_CAVE, gcave, glen, "graphics cave")) {
            notify("graphics: write failed, frame rate only.");
            return RES_SKIPPED;
        }
    }
    if (flen) {
        hexstr(fcave, flen, hex, sizeof(hex));
        logmsg("INFO", "fake 4K cave %u bytes at 0x%llx: %s", flen,
               (unsigned long long)(base + RES_FAKE_CAVE), hex);
        if (res_write(pid, base + RES_FAKE_CAVE, fcave, flen, "fake 4K cave")) {
            notify("resolution: write failed, frame rate only.");
            return RES_SKIPPED;
        }
    }
    if (slen) {
        hexstr(scave, slen, hex, sizeof(hex));
        logmsg("INFO", "scale cave %u bytes at 0x%llx: %s", slen,
               (unsigned long long)(base + RES_SCALE_CAVE), hex);
        if (res_write(pid, base + RES_SCALE_CAVE, scave, slen, "scale cave")) {
            notify("resolution: write failed, frame rate only.");
            return RES_SKIPPED;
        }
    }
    for (i = 0; i < RS_COUNT; i++) {
        struct res_site *s = &st[i];
        if (!s->on)
            continue;
        if (res_write(pid, base + s->rva, s->want, s->len, s->name)) {
            notify("resolution: write failed (%s). Restart RDR2 before playing.",
                   s->name);
            return RES_SKIPPED;
        }
        hexstr(s->want, s->len, hex, sizeof(hex));
        logmsg("OK", "%s at 0x%llx: %s", s->name,
               (unsigned long long)(base + s->rva), hex);
    }
    return RES_PATCHED;
}

/* Waits for the game to size its render and describes it in `line` (for
 * the final notification); "" if it couldn't be seen or didn't match. */
static void res_report(uint32_t pid, uint64_t base, char *line, size_t len) {
    uint32_t sz[6] = {0}, idx, ew, eh;
    unsigned i;
    line[0] = 0;
    for (i = 0; i < RES_SIZES_POLLS; i++) {
        if (!read_sizes(pid, base, sz) && sz[5])
            break;
        usleep(RES_SIZES_USEC);
    }
    if (i == RES_SIZES_POLLS) {
        logmsg("WARN", "the game didn't size its render within %u s",
               RES_SIZES_POLLS * (RES_SIZES_USEC / 1000u) / 1000u);
        return;
    }
    usleep(RES_SIZES_USEC); /* the checkerboard width doubling comes last */
    read_sizes(pid, base, sz);
    logmsg("OK", "base %ux%u, scaled %ux%u, final %ux%u", sz[0], sz[1], sz[2],
           sz[3], sz[4], sz[5]);
    idx = sz[1] > 2159 ? (uint32_t)g_scale_2160 : 0;
    ew = idx ? sz[0] * RATIO_NUM[idx - 1] / RATIO_DEN[idx - 1] : sz[0];
    eh = idx ? sz[1] * RATIO_NUM[idx - 1] / RATIO_DEN[idx - 1] : sz[1];
    if (sz[2] != ew || sz[3] != eh || (g_fake4k && sz[1] == 1080)) {
        logmsg("WARN", "expected %s on a 4K or faked-4K TV", RATIO_NAME[idx]);
        notify("resolution didn't take effect (rendering %ux%u).", sz[2], sz[3]);
        return;
    }
    if (g_room)
        room_report(pid, base);
    if (sz[4] == sz[0] && sz[2] == 3840)
        snprintf(line, len, "Resolution: 3840x2160, the full 4K picture");
    else
        snprintf(line, len, "Resolution: %ux%u%s, %ux%u frame", sz[2], sz[3],
                 sz[4] != sz[0] ? " checkerboard" : "", sz[4], sz[5]);
}

/* the final notification's line about the graphics settings, "" when they're the game's own */
static const char *gfx_line(enum res res) {
    static char line[64];
    line[0] = 0;
    if (g_gfx_count && (res == RES_PATCHED || res == RES_ALREADY))
        snprintf(line, sizeof(line), "\nGraphics: %s, %u settings", GFX_NAME[g_gfx_preset],
                 g_gfx_count);
    return line;
}

/* ----------------------------------------- is the game as it was shipped? */

static long boot_time(void) {
    int mib[2] = {CTL_KERN, KERN_BOOTTIME};
    struct timeval tv = {0, 0};
    size_t len = sizeof(tv);
    return sysctl(mib, 2, &tv, &len, NULL, 0) ? 0 : (long)tv.tv_sec;
}

/* a game process this payload has patched before, since the console started */
static int session_is_ours(uint32_t pid) {
    unsigned p = 0;
    long boot = 0;
    int n;
    FILE *f = fopen(SESSION_PATH, "r");
    if (!f)
        return 0;
    n = fscanf(f, "%u %ld", &p, &boot);
    fclose(f);
    return n == 2 && p == pid && boot == boot_time();
}

static void remember_session(uint32_t pid) {
    FILE *f = fopen(SESSION_PATH, "w");
    if (!f)
        return;
    fprintf(f, "%u %ld\n", pid, boot_time());
    fclose(f);
}

/* The first look at a game nobody should have touched yet. Says what is wrong
 * with it, or NULL when it's clean or can't be told (the later checks decide):
 * two patchers in one game overwrite each other's code. */
static const char *foreign_patch(uint32_t pid) {
    static uint8_t tail[RES_TAIL_LEN];
    uint8_t ctx[64];
    uint64_t base = 0;
    unsigned t, other = 0;
    enum site s = SITE_UNREADABLE;
    /* The resolution patch has about a second, so this only waits for the
     * game to be mapped: other code at the site is an answer too. */
    for (t = 0; t < LOOK_TRIES && other < 3; t++) {
        base = IMG_BASE_DEFAULT;
        s = check_site(pid, base + PATCH_RVA, ctx);
        if (s != SITE_OK && !eboot_base(pid, &base) && base != IMG_BASE_DEFAULT)
            s = check_site(pid, base + PATCH_RVA, ctx);
        if (s == SITE_OK)
            break;
        other += s == SITE_MISMATCH;
        usleep(RES_RESOLVE_USEC);
    }
    if (s != SITE_OK)
        return NULL;
    if (!memcmp(ctx + CTX_OFF, PATCH_NEW, PATCH_LEN))
        return "60 fps is already in it";
    if (!proc_read(pid, base + RES_TAIL_RVA, tail, RES_TAIL_LEN) &&
        !all_zero(tail, RES_TAIL_LEN))
        return "a cheat or patch tool has added code";
    return NULL;
}

/* ------------------------------------------- the part inside the game */

#ifndef HOST_TEST /* test/core/test_game.c tests it */
#include "inject.h"
#include "files.h"

static int proc_next(uint32_t pid, uint64_t from, uint64_t *start, uint64_t *len, int *flags) {
    return ptwalk_next(pid, from, start, len, flags);
}
static int proc_peek(uint32_t pid, uint64_t addr, uint8_t *out, uint32_t len) {
    return xom_hit(addr, len) || mdbg_copyout((pid_t)pid, (intptr_t)addr, out, len) ? -1 : 0;
}
#include "pads.h"
#include "stats.h"

static uint64_t g_base; /* the game's code, while the core runs in it */
/* "P <n>": the core wants to show how the console is doing. */
static void stats_ask(uint32_t pid) {
    host_stats s = stats_read();
    room_use u;
    if (!g_core_at)
        return;
    if (!room_look(pid, g_base, &u))
        s.memory = (int)(u.lent + u.own + u.extra), s.memory_all = (int)(u.lent_all + u.own_all + u.extra);
    if (inj_put(pid, g_core_at + CORE_TABLE + offsetof(core_host, stats), &s, sizeof(s)))
        logmsg("WARN", "couldn't tell the core how the console is doing");
}

static int game_open(uint32_t pid) {
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, (int)pid};
    struct kinfo_proc ki;
    size_t size = sizeof(ki);
    memset(&ki, 0, sizeof(ki));
    if (sysctl(mib, 4, &ki, &size, NULL, 0))
        return errno != ESRCH; /* can't tell: go on */
    /* P_WEXIT: the process is already working on exiting. For about a second after BlockingKill it is
     * still listed and not yet a zombie, but its address space is coming down. Counting it closed then
     * stops anything of ours touching a game whose memory is on its way out. */
    return size && ki.ki_pid == (int)pid && ki.ki_stat != SZOMB && !(ki.ki_flag & P_WEXIT) &&
           !strncmp(ki.ki_comm, "eboot.bin", 9);
}

/* asked 100 times a second while no script has run yet: half an hour at most */
static int core_waiting(uint32_t pid) {
    static unsigned asked;
    if (++asked % 25)
        return 1;
    return game_open(pid) ? asked < 180000 : -1;
}

/* asked 1000 times a second until the game opens its first file: 20 s at most */
static int mods_waiting(uint32_t pid) {
    static unsigned asked;
    if (++asked % 250)
        return 1;
    return game_open(pid) ? asked < 20000 : -1;
}
/* The player's own files. The game reads some of its own once, at the start, so this can't wait. */
static void mods_run(uint32_t pid, const char *title, int already_open) {
    const char *wrong;
    uint64_t base;
    const files_want want = {title, g_mods, g_list_files, g_words, g_buttons};
    if (!g_mods && !g_list_files && !g_words && !g_buttons)
        return;
    if (already_open) {
        logmsg("WARN", "mods and words: RDR2 was already open, they are put in at its start");
        return;
    }
    wrong = res_base(pid, &base) ? "the game's code wasn't found" : files_in(pid, base, &want, mods_waiting);
    if (wrong)
        notify("no mods and words of your own this time: %s.", wrong);
}

/* Puts the core in and stays to write down what it says, until the game is closed. */
static void core_run(uint32_t pid) {
    core_host host = {.port = LOCK_PORT, .triggers = g_triggers, .light = g_light_bar, .menu = g_menu, .buttons = g_buttons, .fps = g_fps, .readout = g_readout, .report = g_report};
    const char *wrong;
    uint64_t base;
    unsigned tries;
    strcpy(host.options, g_options), strcpy(host.favourites, g_favourites), strcpy(host.places, g_places);
    if (g_menu || g_triggers || g_light_bar || g_buttons || g_readout) {
        wrong = res_base(pid, &base) ? "the game's code wasn't found" : (g_base = base, inject(pid, base, &host, core_waiting));
        if (wrong)
            logmsg("WARN", "no menu, trigger effects or numbers on the screen: %s", wrong);
        else if (g_menu)
            notify("in story mode, hold R3 and press Right on the D-pad for the trainer menu.");
    } else {
        wrong = "off";
        for (tries = 0; g_files.at && tries < 90 && game_open(pid); tries++)
            sleep(1); /* what the game has opened by then goes into the log */
    }
    if (wrong && !g_files.at)
        return;
    if (game_open(pid))
        files_report(pid, FILES_LIST);
    if (g_list_texts && game_open(pid) && !res_base(pid, &base))
        files_texts_list(pid, base, TEXTS_PATH);
    if (g_lock >= 0)
        listen_core(g_lock, CONF_PATH, pid, game_open, pads_ask, stats_ask);
    while (g_files.at && game_open(pid)) /* the mods are shown for as long as it runs */
        sleep(1);
    logmsg("INFO", "the game was closed");
    files_hide();
}
#else
static void core_run(uint32_t pid) { (void)pid; }
static void mods_run(uint32_t pid, const char *title, int already_open) { (void)pid, (void)title, (void)already_open; }
#endif

static int finish(int code) {
    if (mem8gb_finish() < 0)
        return EXIT_MEMORY;
    if (code != EXIT_OK && g_res == RES_PATCHED)
        notify("the resolution patch is on; restart RDR2 to undo it.");
    logmsg("INFO", "exit code %d", code);
    if (g_lock >= 0)
        close(g_lock);
    if (g_log)
        fclose(g_log);
    return code;
}

/* The RDR2 that is installed, and its version; empty when there is none. */
static const char *installed(char ver[16]) {
    unsigned i;
    for (i = 0; i < sizeof(TITLE_IDS) / sizeof(TITLE_IDS[0]); i++) {
        read_app_ver(TITLE_IDS[i], ver);
        if (ver[0])
            return TITLE_IDS[i];
    }
    return "";
}

static int send_all(int fd, const char *p, size_t n) {
    while (n) {
        ssize_t k = send(fd, p, n, 0);
        if (k <= 0)
            return -1;
        p += k;
        n -= (size_t)k;
    }
    return 0;
}

/* a file and the 0 after it; one that isn't there is empty */
static int send_file(int fd, const char *path) {
    char buf[4096];
    size_t n;
    int bad = 0;
    FILE *f = fopen(path, "r");
    while (f && !bad && (n = fread(buf, 1, sizeof(buf), f)) > 0)
        bad = send_all(fd, buf, n);
    if (f)
        fclose(f);
    return bad || send_all(fd, "", 1);
}

#include "tile.h"
#include "shelf.h"
/* One number of settings.ini as it is now. */
static int setting_of(const char *key, int without) {
    char line[256];
    int v;
    FILE *f = fopen(CONF_PATH, "r");
    while (f && fgets(line, sizeof(line), f))
        if ((v = setting(line, key)) >= 0)
            without = v;
    if (f)
        fclose(f);
    return without;
}

/* The launcher in the game's artwork and the game's own PS5 tile, unless settings.ini says tile=0.
 * `early`: only what the launcher waits for. */
static void tile(const char *title, int early) {
    static char ours[128];
    char art[256];
    int v;
    if (!setting_of("tile", 1) || !launcher_dir(ours))
        return;
    snprintf(art, sizeof(art), TILE_ART "/%s", title);
    if (early) {
        pictures_make(art, ours);
        return;
    }
    tile_dress(art, ours);
    v = tile_make(art, ours);
    if (v == TILE_MADE)
        notify("the game now has a PS5 tile of its own. It comes to the home screen in a few seconds.");
    else if (v == TILE_FAILED)
        notify("the game's PS5 tile couldn't be made. Is " TILE_DIR " on a full drive?");
}

/* Which tiles the home screen shows. */
static int tiles_wanted(void) {
    const int v = setting_of("tiles", SHELF_ALL);
    return v <= SHELF_GAME ? v : SHELF_ALL;
}
static int tiles(const char *title, int playing) {
    const int want = tiles_wanted(), v = shelf_set(APP_DB, title, want, playing);
    if (v <= 0)
        return v;
    if (v & (SHELF_PS4 | SHELF_LAUNCHER))
        logmsg("INFO", "home screen: tiles=%d%s", want, want && playing ? ", with the PS4 one until the game is closed" : "");
    if (want && v & SHELF_NO_TILE)
        logmsg("WARN", "home screen: the game's PS5 tile isn't there yet, so the others stay");
    return v;
}

/* With the launcher's tile hidden, every start says how to get to it. */
static const char *way_back(void) {
    return tiles_wanted() == SHELF_GAME ? "\nFor the launcher, hold Triangle while the game opens." : "";
}

/* Stays with the game until it is closed, and hides its tile then. */
static void stay(const struct fg_info *fg) {
    unsigned tries;
    tiles(fg->titleid, 1); /* the console showed the launcher again when that closed */
    core_run(fg->pid);
    if (tiles_wanted() == SHELF_ALL)
        return;
#ifdef HOST_TEST
    while (title_is_open(fg->titleid))
#else
    while (game_open(fg->pid))
#endif
        usleep(100000);
    for (tries = 0; tiles(fg->titleid, 0) < 0 && tries < 4; tries++)
        sleep(1); /* the console has its list in hand */
}

/* What the launcher shows: the game, the settings and the last log. */
static int tell(uint16_t port) {
    struct timeval wait = {5, 0};
    struct sockaddr_in sa;
    char ver[16] = "";
    const char *title = installed(ver);
    int bad, fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return 1;
    if (title[0])
        tile(title, 1);
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &wait, sizeof(wait));
    bad = connect(fd, (struct sockaddr *)&sa, sizeof(sa)) ||
          send_all(fd, title, strlen(title) + 1) || send_all(fd, ver, strlen(ver) + 1) ||
          send_file(fd, CONF_PATH) || send_file(fd, LOG_PATH);
    close(fd);
    if (title[0])
        tile(title, 0), tiles(title, 0);
    return bad != 0;
}

/* The launcher asked for the game: it can only start once the launcher is gone.
 * Prepare the title before starting the optional memory worker. */
static int g_start_rc; /* the console's answer; a refusal is below 0 */
static const char *prepare_play(char ver[16]) {
    char launcher[sizeof(g_handoff.launcher)];
    const char *title = installed(ver);
    unsigned i;
    for (i = 0; i < sizeof(launcher) - 1; i++)
        launcher[i] = g_handoff.launcher[i];
    launcher[i] = 0;
    if (!title[0]) {
        notify("Red Dead Redemption 2 isn't installed");
        return NULL;
    }
    for (i = 0; launcher[0] && title_is_open(launcher); i++) {
        if (i == LAUNCHER_CLOSES_TRIES) {
            notify("the launcher didn't close. Start RDR2 from the home screen");
            return NULL;
        }
        usleep(LAUNCHER_CLOSES_USEC);
    }
    if (title_is_open(title))
        return NULL;
    tile(title, 0); /* the game's own tile keeps up with the launcher's folder this way too */
    tiles(title, 1);
    return title;
}

static void start_play(const char *title, const char *ver, int memory_ready) {
    if (memory_ready)
        mem8gb_log_line("starting %s after launcher exit and worker readiness", title);
    unsigned long call_ms = elapsed_ms();
    g_start_rc = title_start(title);
    if (memory_ready)
        mem8gb_log_line("launch returned title=%s duration_ms=%lu result=0x%x", title,
                        elapsed_ms() - call_ms, (unsigned)g_start_rc);
    /* it can answer an error and still start the game: what comes to the front decides */
    logmsg("INFO", "asked the console to start %s v%s (0x%x)", title, ver, (unsigned)g_start_rc);
}

/* Poll the running game until a supported RDR2 title shows up. `asked`: the title we have just started,
 * so it is new even when it is there at the first look, and the console is asked again when it refused.
 * Returns 0 (found), 1 (timed out), 2 (Play was pressed again) or -1 (process list unavailable). */
static int wait_for_game(struct fg_info *fg, const char *asked, int *already_open) {
    unsigned poll, fails = 0, starts = 1, same = 0;
    uint32_t last_pid = 0;
    int refused = 0;
    for (poll = 0; poll < WAIT_POLLS; poll++) {
        if (fg_app(fg)) {
            if (++fails > LIST_TRIES)
                return -1;
            logmsg("WARN", "process list failed (%u/%u)", fails, LIST_TRIES);
            sleep(1);
            continue;
        }
        fails = 0;
        if (fg->pid && is_wanted_title(fg->titleid)) {
            *already_open = poll == 0 && !asked;
            read_app_ver(fg->titleid, fg->app_ver);
            return 0;
        }
        if (asked_to_go() && !(asked && title_is_open(asked)))
            return 2;
        /* Our own pages are no news. Neither is an app without a title id, unless it stays: that is our own
         * payload while the ELF loader starts it, each time the launcher opens. */
        same = fg->pid && fg->pid == last_pid ? same + 1 : 0;
        if (fg->pid && fg->titleid[0] == '?') {
            if (same == NAMELESS_POLLS)
                logmsg("INFO", "an app without a title id is open (pid %u)", fg->pid);
        } else if (fg->pid && !same && strcmp(fg->titleid, GAME_TILE) && strcmp(fg->titleid, LAUNCHER_TILE)) {
            logmsg("INFO", "other app in front: %s (pid %u)", fg->titleid, fg->pid);
            notify("%s is not RDR2, still waiting", fg->titleid);
        }
        last_pid = fg->pid;
        if (asked && g_start_rc < 0 && !refused && poll && poll % START_AGAIN == 0 && !fg->pid && !title_is_open(asked)) {
            if (starts++ < START_TRIES) {
                logmsg("WARN", "the console didn't start the game (0x%x), asking again", (unsigned)g_start_rc);
                g_start_rc = title_start(asked);
            } else {
                refused = 1;
                notify("the console refused to start RDR2 (0x%x). Start it from the home screen", (unsigned)g_start_rc);
            }
        }
        if (asked && !refused && poll == 1500)
            notify("RDR2 hasn't started. Start it from the home screen");
        if (poll && poll % 1500 == 0)
            logmsg("INFO", "still waiting for RDR2 (%u s)", poll / 50);
        usleep(POLL_USEC);
    }
    return 1;
}

int main(void) {
    struct fg_info fg;
    uint8_t ctx[64];
    uint64_t target, res_base_addr = 0;
    enum res res = RES_OFF;
    char res_line[96] = "";
    unsigned tries;
    unsigned long found_ms;
    int already_open = 0, mismatch, rc;
    const char *asked = NULL;
    char launch_ver[16] = "";
    int memory_ready = 0;
    char when[32] = "?";
    time_t now = time(NULL);
    struct tm tm;

    clock_gettime(CLOCK_MONOTONIC, &g_t0);
#ifndef HOST_TEST
    syscall(SYS_thr_set_name, -1, PROC_NAME); /* else it's "payload.elf" */
#endif

    if (g_handoff.tell_port)
        return tell(g_handoff.tell_port);

    /* lock before opening the log, so a second copy can't truncate it. The one
     * that stayed with the last game needs a moment to see it closed, and one that
     * still waits for a game that never came makes way. */
    for (tries = 0; (rc = lock_instance()) && g_handoff.play && tries < 25; tries++) {
        if (!tries)
            make_way();
        usleep(200000);
    }
    if (rc) {
        notify("already running, this copy exits");
        return EXIT_ALREADY_RUNNING;
    }
    log_open();
    if (localtime_r(&now, &tm))
        strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", &tm);
    logmsg("INFO", "RDR2 PS5 PORT v%s started %s", TOOL_VERSION, when);
    logmsg("INFO", "built on rdr2-60fps-runtime-patcher by armanate, "
           "rdr2-60fps-autopatch by KurohaXR and the patch by Jao");
    logmsg("INFO", "log: %s", g_log ? LOG_PATH : "(could not open)");

    logmsg("INFO", "console firmware %x.%02x", kernel_get_fw_version() >> 24,
           (kernel_get_fw_version() >> 16) & 0xff);
    take_settings();
    load_settings();
    logmsg("INFO", "settings: %d fps%s, checkerboard %s, full 4K %s, render scale %s (%d), "
           "graphics %s (%u settings changed)", g_fps, g_fps ? "" : " (no limit)", g_fake4k ? "on" : "off", g_native4k > (g_fps == 60) ? "on" : "off",
           RATIO_NAME[g_scale_2160], g_scale_2160, GFX_NAME[g_gfx_preset], g_gfx_count);
    logmsg("INFO", "settings: 8 GiB memory %s", g_mem8gb ? "on (experimental)" : "off");
    if (g_handoff.play)
        asked = prepare_play(launch_ver);
    if (g_mem8gb) {
        if (!mem8gb_available(mem8gb_fw_raw())) {
            notify("8 GiB memory isn't available on this firmware. RDR2 runs with its usual memory.");
        } else if (g_handoff.play && !asked) {
            mem8gb_log_line("no fresh launch requested, skipping memory setup");
            notify("8 GiB memory needs a fresh start. Close RDR2 and reopen the launcher.");
        } else if (mem8gb_begin() == 0) {
            memory_ready = 1;
        } else {
            /* Do not leave an unattended request behind or issue another fallback notice. */
            if (mem8gb_finish() < 0) {
                mem8gb_log_line("memory cleanup incomplete, automatic launch cancelled");
                return EXIT_MEMORY;
            }
        }
    }

    /* 1) wait for the game */
    if (asked)
        start_play(asked, launch_ver, memory_ready);
    else if (!g_handoff.play)
        notify("ready. Start Red Dead Redemption 2 (waiting up to 10 min)");
    rc = wait_for_game(&fg, asked, &already_open);
    if (rc < 0) {
        notify("couldn't list running apps. Nothing changed.");
        return finish(EXIT_NO_PROC_LIST);
    }
    if (rc == 2) {
        logmsg("INFO", "Play was pressed again, the new copy goes on");
        return finish(EXIT_REPLACED);
    }
    if (rc > 0) {
        notify("RDR2 was not started within 10 min. Closed, nothing changed.");
        return finish(EXIT_NO_GAME);
    }
    found_ms = elapsed_ms();
    logmsg("OK", "RDR2 found: %s v%s pid %u%s", fg.titleid, fg.app_ver, fg.pid,
           already_open ? " (was already open)" : "");

    if (memory_ready)
        mem8gb_started(fg.titleid);

    /* 2) version gate: the patch is for 1.32 only */
    if (!fg.app_ver[0]) {
        logmsg("WARN", "game version unknown (" APPMETA_DIR "/%s/param.sfo can't be read), relying on the byte check", fg.titleid);
    } else if (strncmp(fg.app_ver, WANT_APP_VER, strlen(WANT_APP_VER))) {
        notify("game version %s is not supported (needs %s). Nothing changed.",
               fg.app_ver, WANT_APP_VER);
        return finish(EXIT_BAD_VERSION);
    }
    if (!already_open && !session_is_ours(fg.pid)) {
        const char *why = foreign_patch(fg.pid);
        if (why) {
            notify("this game isn't clean: %s. Nothing changed. Use the plain "
                   "1.32 update and no other patch tool.", why);
            return finish(EXIT_FOREIGN);
        }
        remember_session(fg.pid); /* before the first write */
    }

    /* 3) resolution first: it has to land before the game applies its
     * settings; whatever happens here, the 60fps patch still follows */
    if (g_fake4k || g_scale_2160 || g_gfx_count || g_native4k > (g_fps == 60)) {
        if (already_open)
            notify("resolution: RDR2 was already open, it's set at startup. "
                   "Load this before starting RDR2 for 4K and graphics; frame rate only.");
        else
            g_res = res = res_patch(fg.pid, &res_base_addr);
        if (res == RES_PATCHED)
            logmsg("OK", "resolution patched %lu ms after the game was found",
                   elapsed_ms() - found_ms);
    }

    if (g_fps == 30) {
        order_patch(fg.pid); /* the menu can switch to 60 */
        mods_run(fg.pid, fg.titleid, already_open);
        if (res == RES_PATCHED || res == RES_ALREADY) {
            remember_session(fg.pid);
            res_report(fg.pid, res_base_addr, res_line, sizeof(res_line));
        }
        notify("quality mode, 30 fps.%s%s%s%s", res_line[0] ? "\n" : "", res_line,
               gfx_line(res), way_back());
        stay(&fg);
        return finish(EXIT_OK);
    }

    /* 4) locate and verify the 60fps patch site */
    if (resolve_target(fg.pid, &target, ctx, &tries, &mismatch)) {
        if (mismatch)
            notify("game code doesn't match the 1.32 patch. Nothing changed.");
        else
            notify("couldn't read game memory after %u tries. Nothing changed.",
                   tries);
        return finish(EXIT_NO_TARGET);
    }
    if (!memcmp(ctx + CTX_OFF, PATCH_NEW, PATCH_LEN)) {
        notify("60fps already ON for this game session");
        return finish(EXIT_OK);
    }
    if (memcmp(ctx + CTX_OFF, PATCH_ORIG, PATCH_LEN)) {
        notify("unexpected bytes %02x %02x %02x. Nothing changed.",
               ctx[CTX_OFF], ctx[CTX_OFF + 1], ctx[CTX_OFF + 2]);
        return finish(EXIT_UNEXPECTED);
    }

    /* 5) write + read back */
    rc = apply_patch(fg.pid, target, &tries);
    if (rc == -2) {
        notify("bytes changed under us. Nothing changed.");
        return finish(EXIT_UNEXPECTED);
    }
    if (rc) {
        notify("write failed after %u tries. Game left as it was.", tries);
        return finish(EXIT_WRITE_FAIL);
    }
    remember_session(fg.pid);
    logmsg("OK", "patched %lu ms after the game was found",
           elapsed_ms() - found_ms);

    rc = order_patch(fg.pid);
    mods_run(fg.pid, fg.titleid, already_open);

    /* 6) what resolution the game picked */
    if (res == RES_PATCHED || res == RES_ALREADY)
        res_report(fg.pid, res_base_addr, res_line, sizeof(res_line));
    if (already_open)
        notify("applied, but RDR2 was already open. If it stays at 30fps: "
               "close the game, load this payload again, then start RDR2.%s",
               rc ? "\nThe picture can freeze at 60: see the log." : "");
    else
        notify("%s.%s%s%s%s%s", g_fps ? "performance mode, 60 fps" : "quality mode without a limit", res_line[0] ? "\n" : "", res_line,
               gfx_line(res), rc ? "\nThe picture can freeze at 60: see the log." : "", way_back());
    stay(&fg);
    return finish(EXIT_OK);
}
