/*
 * sgsys.c - CPU, RAM and storage use for the page's Status card (step 8.18), #included by
 * sgtap.c after sgtilt.c. Writer thread only (sgweb_tick, every 0.5 s):
 *   CPU %  = busy share of all cores over the last 2 s (/proc/stat "cpu" line, idle + iowait
 *            = not busy), cores = "cpuN" lines, load = /proc/loadavg (1 min);
 *   RAM    = MemTotal and MemAvailable of /proc/meminfo (kB), every 2 s;
 *   storage = statfs of the print files, logs, machine data and the app volume, every 10 s.
 * live.json "sys":{cpu,cores,load,mt,ma,fs:[[name,used_kB,total_kB],..],ui:{..}}, "sys":null
 * before the first CPU sample. Read only, nothing in the app is touched.
 *
 * UI loop sleep (step 8.22): tools/patch_cpu.py (8.21) routes chitu's main loop (UI update +
 * lv_timer_handler, 0x188ac..0x188b4) through a stub at 0x2c14b4: movw r0, #us; bl usleep;
 * b 0x188ac. Our usleep below sees that call by its return address (U_RET) and sleeps the
 * dashboard's value instead: one value while printing (UI page 10, the print page), one when idle.
 * Nothing in the app is written; with libsgtap off the stub's own value applies. Only if the
 * stub's words are the patch's (else pass-through). Settings <csvdir>/UISLEEP "IDLE PRINT" (ms,
 * 5-500, default 50 200), command "uisleep IDLE PRINT"; live.json sys.ui {ok,idle,print,cur}.
 *
 * GAUGE RATE (16K, docs/strain_gauge_board_fw.txt "CHITU SIDE"): chitu's strain gauge poll loop sleeps 10 ms three times per
 * reading (after a partial frame, after a valid frame, before the next request) -> ~30 ms + the board's reply time per reading.
 * With a fast board (2_40hz / 4_640hz image) our usleep paces it by return address: partial frame 1 ms, valid frame 0, next
 * request when 1 s / rate has passed since the previous one. Setting <csvdir>/GAUGERATE "0|40|80|120" (0 = stock sleeps),
 * command "gaugerate N". Only with the call sites' code words (gr_sig_target) and without /customer/mod/sggauge_disable.
 * The stock board answers only every ~170 ms: pacing then changes nothing. Gauge sync (sgtilt.c) is off while paced.
 * live.json sys.gr {ok,set}.
 */
#include <sys/statfs.h>

#define U_LOOP     SG_U_LOOP   /* main loop: bl UI update; bl LVGL; b -> stub */
#define U_BACK     SG_U_BACK
#define U_STUB     SG_U_STUB   /* patch_cpu.py: movw r0, #us; bl usleep@plt; b U_LOOP */
#define U_PLT      SG_U_PLT    /* usleep@plt */
#define U_RET      (U_STUB + 8)
#define U_MIN      5
#define U_MAX      500
#define U_DEF_IDLE 50          /* touch screen in use */
#define U_DEF_PRINT 200        /* nobody touches the screen during a print */

static int (*real_usleep)(useconds_t);
static void sgpick_tick(void);         /* sgpick.c: UI thread work at the UI loop's sleep */
static volatile int u_ok;              /* stub found: the wrapper may act */
static volatile unsigned u_cur_us;     /* what the UI loop sleeps now (0 = the stub's value) */
static int u_idle = U_DEF_IDLE, u_print = U_DEF_PRINT, u_printing;
#ifdef SG_GR_POLL
static uint64_t gr_t;                  /* poll thread: time of the last request (that thread only) */
#endif

static int gr_valid(int r) { return r == 0 || r == 40 || r == 80 || r == 120; }
#ifdef SG_GR_POLL
static int gr_loaded;                  /* GAUGERATE read (or set by the command) */
#endif

#ifdef SG_GR_POLL
static void gr_load(void)
{
    char path[160], b[16];
    int fd, r = 0;
    ssize_t n;
    snprintf(path, sizeof path, "%s/GAUGERATE", sg_csvdir);
    fd = real_open(path, O_RDONLY | O_CLOEXEC);
    n = fd >= 0 ? read(fd, b, sizeof b - 1) : -1;
    if (fd >= 0)
        real_close(fd);
    if (n > 0) {
        b[n] = 0;
        for (const char *p = b; *p >= '0' && *p <= '9' && r < 1000; p++)
            r = r * 10 + (*p - '0');
    }
    gr_rate = gr_valid(r) ? r : 0;
}
#endif

/* "0|40|80|120" */
static void sggr_cmd(const char *c, char *res, size_t len)
{
    char path[160], line[16];
    int r = 0, fd, k;
    const char *p = c;
    while (*p >= '0' && *p <= '9' && r < 1000)
        r = r * 10 + (*p++ - '0');
    if (p == c || *p || !gr_valid(r)) {
        snprintf(res, len, "error: gauge rate 0, 40, 80 or 120");
        return;
    }
    if (!gr_ok) {
        snprintf(res, len, "error: gauge pacing not available with this firmware");
        return;
    }
    snprintf(path, sizeof path, "%s/GAUGERATE", sg_csvdir);
    k = snprintf(line, sizeof line, "%d\n", r);
    fd = real_open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0 || write(fd, line, (size_t)k) != k) {
        if (fd >= 0)
            real_close(fd);
        snprintf(res, len, "error: saving the gauge rate failed");
        return;
    }
    real_close(fd);
    gr_rate = r;
#ifdef SG_GR_POLL
    gr_loaded = 1;
#endif
    snprintf(res, len, r ? "ok: gauge polled %d times per second" : "ok: gauge polling stock", r);
}

static const struct { const char *name, *path; } s_fs[] = {
    {"files", "/media/mmcblk0p3"}, {"logs", "/media/mmcblk0p2"},
    {"machine", "/media/mmcblk0p1"}, {"app", "/customer"},
};
#define S_NFS (int)(sizeof s_fs / sizeof s_fs[0])

static struct {
    int have, cores;
    double cpu, load;
    unsigned long long busy0, total0;
    unsigned long mt, ma;
    struct { int ok; unsigned long used, total; } fs[S_NFS];
} s_sys;

/* next unsigned number in p (advances p), 0 at the end */
static unsigned long long s_num(const char **p)
{
    unsigned long long v = 0;
    while (**p && (**p < '0' || **p > '9') && **p != '\n')
        (*p)++;
    while (**p >= '0' && **p <= '9')
        v = v * 10 + (unsigned)(*(*p)++ - '0');
    return v;
}

/* kB value of "Key:" in /proc/meminfo text, 0 = not found */
static unsigned long s_mem(const char *buf, const char *key)
{
    const char *p = strstr(buf, key);
    if (!p)
        return 0;
    p += strlen(key);
    return (unsigned long)s_num(&p);
}

/* the CPU use for the job log (sglog.c csv_row): 1 = value in *cpu */
static int sgsys_cpu(double *cpu)
{
    *cpu = s_sys.cpu;
    return s_sys.have;
}

static void s_cpu(void)
{
    char buf[512];
    const char *p = buf, *l;
    unsigned long long f[8], total = 0, busy;
    int cores = 0;
    if (read_small("/proc/stat", buf, sizeof buf) <= 0 || strncmp(buf, "cpu ", 4) != 0)
        return;
    for (int i = 0; i < 8; i++) {           /* user nice system idle iowait irq softirq steal */
        f[i] = s_num(&p);
        total += f[i];
    }
    busy = total - f[3] - f[4];
    for (l = strchr(buf, '\n'); l && strncmp(l + 1, "cpu", 3) == 0; l = strchr(l + 1, '\n'))
        cores++;
    if (s_sys.total0 && total > s_sys.total0) {
        s_sys.cpu = 100.0 * (double)(busy - s_sys.busy0) / (double)(total - s_sys.total0);
        s_sys.have = 1;
    }
    s_sys.busy0 = busy;
    s_sys.total0 = total;
    if (cores)
        s_sys.cores = cores;
    if (read_small("/proc/loadavg", buf, sizeof buf) > 0)
        s_sys.load = parse_k(buf);
    if (read_small("/proc/meminfo", buf, sizeof buf) > 0) {
        s_sys.mt = s_mem(buf, "MemTotal:");
        s_sys.ma = s_mem(buf, "MemAvailable:");
    }
}

static void s_disks(void)
{
    for (int i = 0; i < S_NFS; i++) {
        struct statfs st;
        s_sys.fs[i].ok = statfs(s_fs[i].path, &st) == 0 && st.f_blocks > 0;
        if (s_sys.fs[i].ok) {
            unsigned long kb = (unsigned long)st.f_bsize / 1024u;
            s_sys.fs[i].total = (unsigned long)st.f_blocks * kb;
            s_sys.fs[i].used = (unsigned long)(st.f_blocks - st.f_bfree) * kb;
        }
    }
}

/* ARM b / bl from a to t */
static uint32_t u_branch(uint32_t a, uint32_t t, int link)
{
    return (link ? 0xeb000000u : 0xea000000u) | (((t - (a + 8)) >> 2) & 0xffffffu);
}

static int u_valid(double i, double p)
{
    return i == (int)i && p == (int)p && i >= U_MIN && i <= U_MAX && p >= U_MIN && p <= U_MAX;
}

/* "IDLE PRINT" ms: 1 = parsed and valid */
static int u_parse(const char *c, int *i, int *p)
{
    double v[2];
    if (parse_nums(c, v, 2) != 2 || !u_valid(v[0], v[1]))
        return 0;
    *i = (int)v[0];
    *p = (int)v[1];
    return 1;
}

static void u_load(void)
{
    char path[160], buf[32];
    int i, p;
    snprintf(path, sizeof path, "%s/UISLEEP", sg_csvdir);
    if (read_small(path, buf, sizeof buf) > 0 && u_parse(buf, &i, &p)) {
        u_idle = i;
        u_print = p;
    }
}

/* set + save: 1 = ok, else res = the error */
static int u_apply(int i, int p, char *res, size_t len)
{
    char path[160], line[32];
    int n;
    if (!u_ok) {
        snprintf(res, len, "error: UI loop sleep not available (chitu without the CPU patch)");
        return 0;
    }
    u_idle = i;
    u_print = p;
    n = snprintf(line, sizeof line, "%d %d\n", i, p);
    snprintf(path, sizeof path, "%s/UISLEEP", sg_csvdir);
    if (!write_small(path, line, n)) {
        snprintf(res, len, "error: set, but saving %s failed", path);
        return 0;
    }
    return 1;
}

static void sgsys_ui_cmd(const char *c, char *res, size_t len)
{
    int i, p;
    if (!u_parse(c, &i, &p)) {
        snprintf(res, len, "error: bad uisleep command");
        return;
    }
    u_apply(i, p, res, len);
}

static void sgsys_tick(void)
{
    static unsigned ticks;
    if (ticks == 0 && in_chitu && access("/customer/mod/sguisleep_disable", F_OK) != 0)
        u_ok = SG_UISLEEP && HW(U_BACK) == u_branch(U_BACK, U_STUB, 0) &&
               (HW(U_STUB) & 0xfff0f000u) == 0xe3000000u &&      /* movw r0, #imm */
               HW(U_STUB + 4) == u_branch(U_STUB + 4, U_PLT, 1) &&
               HW(U_STUB + 8) == u_branch(U_STUB + 8, U_LOOP, 0);
    if (ticks == 0) {
#ifdef SG_GR_POLL
        int ok = in_chitu && access("/customer/mod/sggauge_disable", F_OK) != 0;
        for (unsigned i = 0; ok && i < sizeof gr_sig_target / sizeof gr_sig_target[0]; i++)
            if (HW(gr_sig_target[i].a) != gr_sig_target[i].w)
                ok = 0;
        gr_ok = ok;
#endif
    }
#ifdef SG_GR_POLL
    if (gr_ok && !gr_loaded && ticks % 20 == 0 && access(sg_csvdir, F_OK) == 0) {   /* once the data partition is mounted */
        gr_loaded = 1;
        gr_load();
    }
#endif
    if (ticks % 20 == 0)
        u_load();
    u_printing = h_ok ? HW(H_PSTATE) == 10 : s_active;
    u_cur_us = u_ok ? 1000u * (unsigned)(u_printing ? u_print : u_idle) : 0;
    sgspi_tick();
    sgdisp_tick();
    sgmx_tick();
    sglayer_tick();
    if (ticks % 4 == 0)
        s_cpu();
    if (ticks % 20 == 0)
        s_disks();
    ticks++;
}

static int sgsys_json(char *buf, size_t len)
{
    int n, first = 1;
    if (!s_sys.have)
        return snprintf(buf, len, ",\"sys\":null");
    n = snprintf(buf, len, ",\"sys\":{\"cpu\":%.1f,\"cores\":%d,\"load\":%.2f,\"mt\":%lu,\"ma\":%lu,\"fs\":[",
                 s_sys.cpu, s_sys.cores, s_sys.load, s_sys.mt, s_sys.ma);
    for (int i = 0; i < S_NFS && n < (int)len; i++) {
        if (!s_sys.fs[i].ok)
            continue;
        n += snprintf(buf + n, len - (size_t)n, "%s[\"%s\",%lu,%lu]", first ? "" : ",", s_fs[i].name,
                      s_sys.fs[i].used, s_sys.fs[i].total);
        first = 0;
    }
    if (n < (int)len)
        n += snprintf(buf + n, len - (size_t)n, "],\"ui\":{\"ok\":%d,\"idle\":%d,\"print\":%d,\"cur\":%u},\"gr\":{\"ok\":%d,\"set\":%d}}",
                      u_ok, u_idle, u_print, u_cur_us / 1000u, gr_ok, gr_rate);
    return n;
}

/* chitu's usleep: the UI loop's call (return address in the stub) sleeps the set value */
int usleep(useconds_t us)
{
    if (!real_usleep)
        real_usleep = (int (*)(useconds_t))dlsym(RTLD_NEXT, "usleep");
    void *ra = __builtin_return_address(0);
    if (u_ok && ra == (void *)(uintptr_t)U_RET) {
        sgpick_tick();                                       /* between two lv_timer_handler runs */
        if (u_cur_us)
            us = u_cur_us;
    }
#ifdef SG_GR_POLL
    else if (gr_ok && gr_rate && us == 10000u) {
        if (ra == (void *)(uintptr_t)SG_GR_FRAME)
            return 0;                                        /* valid frame: straight on */
        if (ra == (void *)(uintptr_t)SG_GR_PART)
            us = 1000;                                       /* partial frame: read again after 1 ms */
        else if (ra == (void *)(uintptr_t)SG_GR_POLL) {      /* next request 1 s / rate after the previous one */
            uint64_t now = now_us(), per = 1000000u / (unsigned)gr_rate;
            us = gr_t && now < gr_t + per ? (useconds_t)(gr_t + per - now) : 0;
            gr_t = now + us;
            if (!us)
                return 0;
        }
    }
#endif
    if (real_usleep)
        return real_usleep(us);
    struct timespec t = {(time_t)(us / 1000000u), (long)(us % 1000000u) * 1000};
    return nanosleep(&t, NULL);
}
