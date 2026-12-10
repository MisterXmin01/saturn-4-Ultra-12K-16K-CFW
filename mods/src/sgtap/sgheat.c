/*
 * sgheat.c - resin vat heating from the dashboard (step 8.9), #included by sgtap.c after
 * sglog.c and before sgweb.c. Does what the touch screen does, from our writer thread
 * (chitu is non-PIE: fixed addresses, see docs/tank_heating.txt):
 *   - reads the vat temperature, the heater state and the settings for live.json and the
 *     CSV (column tank_c);
 *   - command "heat P TPRE H TPRINT" (sgweb.c run_cmd): P = pre-heat now 0|1,
 *     TPRE = pre-heat target, H = heating during print 0|1, TPRINT = print target (C).
 *     All checked first, then applied together: targets -> live machine params + the
 *     app's own saver (machine_param_ref.bin), H -> live ui param + ui saver; pre-heat
 *     on/off like the touch screen (heater state 3 + RAM flag; refused while printing or
 *     without a working sensor, or at/above the vat limit).
 *   - RESIN MIXING (replaces "Plate into the resin"): command "mix MIN" (0 = stop): the build plate goes to Z low (the old
 *     pre-heat position: 6 mm, 3 mm with the factory Z values), then up to Z low + 30 mm and down again, at 5 mm/s over the whole travel, for MIN
 *     minutes counted from the first arrival at Z low; it ends by rising to Z = 50 mm (also after Stop). App's own axis_move (the foreign matter guard acts on the way down); one
 *     move at a time, the next when the app logs "axis 0 is idle". Stop / pre-heat off / print job / guard trip: axis_stop (guard trip / print job: stays put), else Stop / pre-heat off: up to 50 mm.
 *     FIRST DESCENT TO Z LOW = THE FOREIGN MATTER CHECK: it runs at 2.5 mm/s (as the resin probe) with the app's guard active (cold, viscous resin
 *     made the 5 mm/s strokes trip the guard on resin drag alone). If it arrives without a trip, the live limit (+0x230) is raised to INT_MAX for the rest of the mixing
 *     (restored on stop / done / pre-heat off / print job / guard-less exit), and the strokes run at 5 mm/s; live.json heat.mixg = 1 while the guard is ignored.
 *     Idle printer, Z homed, guard armed only. The "heat" command's 5th number (old plate option) is accepted and ignored.
 * Only inside /customer/resources/chitu V1.5.9: every code word below must match before
 * anything is read or written, else heating is off (live.json "heat": null).
 *   - HEATER MODE (command "heatmode 0|1|2", file <csvdir>/HEATMODE, live.json heat.hmode / heat.hcont): 0 = stock (the app heats
 *     in the wait only; Wait & heat as before), 1 = all the time: while a print runs with "heating during print" on, the thermostat
 *     of the heated wait (sgwait.c heat_govern: off at the print target - 0.5 C, 30 s hold, on at - 1.0 C, heater mode 2 = the app's
 *     own print pulse) also runs through the exposure, the lift and the release; 2 = the same, but the heater stays off while a wait
 *     is being measured (dynamic wait / tare in the wait not settled yet: clean force readings). The step is sgwait.c heat_cont_step.
 *     Safety as before: sensor present and ok, print target 20..60 C, the app's vat limit and its own checks stay in force; the mode
 *     never acts outside a print job and puts the heater back to off when the job ends.
 * Kill switch: /customer/mod/sgheat_disable (checked at start).
 */

#if SG_HAS_HEATER
#define H_DEV      SG_H_DEV    /* heater: +0 sensor present, +4 vat C (float), +0x114 state,
                                  +0x118 ok (u8). state: 0 off, 1 print warm-up, 2 pulse, 3 pre-heat */
#define H_SETSTATE SG_H_SETSTATE /* void set_heater_state(int) */
#else
static volatile uint32_t h_dev_none;   /* 12K: no heater object; never dereferenced (h_heat = 0) */
#define H_DEV      ((uintptr_t)&h_dev_none)
#define H_SETSTATE ((uintptr_t)0)
#endif
#define H_PSTATE   SG_PSTATE   /* UI current page, 10 = print page ("printing") */
#define H_UI       SG_UI       /* live ui params: +0x14 heat during print, +0x15 pre-heat (RAM) */
#define H_MACH     SG_MACH     /* live machine params: +0x194 vat limit, +0x198 print target,
                                  +0x1a0 pre-heat target (int32, C) */
#define H_SAVEMACH SG_SAVE_MACH /* int save_machine_params(void), app mutex inside */
#define H_SAVEUI   SG_SAVE_UI  /* int save_ui_params(void), app mutex inside */
#define H_TMIN     20
#define H_TPREMAX  50         /* pre-heat (raised from 40 to the print limit: pre-heat 1-2 C above the print target); the page warns above 30 */
#define H_TPRTMAX  50

#define HW(a)  (*(volatile uint32_t *)(uintptr_t)(a))
#define HB(a)  (*(volatile uint8_t *)(uintptr_t)(a))
#define HI(a)  (*(volatile int32_t *)(uintptr_t)(a))
#define HF(a)  (*(volatile float *)(uintptr_t)(a))

static int in_chitu;                  /* set by sgtap_init: exe is the real app */
static int h_ok;                      /* 1 = core app code verified (Z axis, savers, printer state) */
static int h_heat;                    /* 1 = h_ok and target has a built-in vat heater (16K only) */
static int h_mode;                    /* heater mode 0 stock, 1 all the time, 2 all the time except while a wait is measured */
static int h_cont;                    /* 1 = the all-the-time thermostat switched the heater on (it switches it off again) */
static uint64_t h_cont_off;           /* us: that thermostat switched it off (0 = not) */

/* target-specific code words from sgaddr.h that the addresses above depend on */
#define h_sig h_sig_target

static void z_load(void);
static void hm_load(void);
static int parse_int(const char **p, int *v);

static void sgheat_init(void)
{
    if (!in_chitu || access("/customer/mod/sgheat_disable", F_OK) == 0)
        return;
    for (unsigned i = 0; i < sizeof h_sig / sizeof h_sig[0]; i++)
        if (HW(h_sig[i].a) != h_sig[i].w)
            return;
    h_ok = 1;
    h_heat = SG_HAS_HEATER;
    z_load();
    hm_load();
}

/* the heater mode from <csvdir>/HEATMODE, once the data partition is mounted (it may not be at app start: then the
 * mode stayed stock until it was chosen again). Called at init and every 10 s (sgweb.c load_settings) until it worked. */
static int h_mode_loaded;
static void hm_load(void)
{
    char path[160], b[8];
    int fd;
    ssize_t r;
    if (h_mode_loaded || !h_heat || access(sg_csvdir, F_OK) != 0)
        return;
    h_mode_loaded = 1;
    snprintf(path, sizeof path, "%s/HEATMODE", sg_csvdir);
    fd = real_open(path, O_RDONLY | O_CLOEXEC);
    r = fd >= 0 ? read(fd, b, sizeof b - 1) : -1;
    if (fd >= 0)
        real_close(fd);
    if (r > 0 && b[0] >= '0' && b[0] <= '2')
        h_mode = b[0] - '0';
}

/* "heatmode 0|1|2" (see the header) */
static void sgheat_mode_cmd(const char *c, char *res, size_t len)
{
    char path[160];
    int fd;
    while (*c == ' ')
        c++;
    if (!h_heat) {
        snprintf(res, len, "error: heating not available");
        return;
    }
    if (!(c[0] >= '0' && c[0] <= '2') || c[1]) {
        snprintf(res, len, "error: heatmode 0|1|2");
        return;
    }
    h_mode = c[0] - '0';
    h_mode_loaded = 1;
    snprintf(path, sizeof path, "%s/HEATMODE", sg_csvdir);
    if ((fd = real_open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644)) >= 0) {
        if (write(fd, c, 1) < 0) {}
        real_close(fd);
    }
    snprintf(res, len, "ok");
}

/* ---- plate move with the dashboard's pre-heat ---- */
#define Z_PTR      SG_Z_PTR    /* axis structs [axis]; Z = 0 */
#define Z_MOVE     SG_Z_MOVE   /* void axis_move(int axis, int flags, float mm, float mm_s); flags 0 = absolute */
#define Z_STOP     SG_Z_STOP   /* void axis_stop(int axis): driver stop + queues flushed + position re-read; the app's own stop path calls it for axis 0 (Z) */
#define Z_ARMED    SG_Z_ARMED  /* int: first sg calibration of the session done = foreign matter guard armed */
#define Z_MIX_SPD  5.0f        /* mm/s, the whole travel */
#define Z_CHK_SPD  2.5f        /* mm/s: the first descent to Z low (the foreign matter check), as the resin probe of the print start */
#define Z_LIMIT    (H_MACH + SG_MS_FOREIGN) /* int: foreign matter limit (I206 C) the app's guard reads at every check */
#define Z_LIM_OFF  0x7fffffff  /* the limit while the mixing ignores the guard */
#define Z_END      50.0f       /* mm: where the plate goes when the mixing ends or is stopped */
#define Z_MIX_SPAN 30.0f       /* mm: Z high = Z low + this */
#define Z_PRE_FLEX 6.0f        /* mm: plate position while pre-heating (flex plate / not factory values) */
#define Z_PRE_STD  3.0f        /* mm: the same with the factory Z values (Flex Plate switch off, sgmach.c) */
static float z_pre_mm(void);   /* sgmach.c */

static int z_opt;              /* the old plate option: always 0 now (kept for the settings snapshot) */
static int z_quiet;            /* set by the settings restore: changing the option must not move the plate */
static int z_st;               /* 0 idle, 4 a mixing stroke is moving, 5 the plate rises to 50 mm at the end or after a stop */
static volatile int wt_busy;      /* 1 = a Wait Times Testing run owns the plate and the tilt (sgwtest.c) */
static int mix_chk;            /* 0 = the first descent (slow, guard active) not done yet, 1 = done: the guard is ignored */
static int g_off;              /* 1 = we hold the foreign matter limit at Z_LIM_OFF */
static int g_saved;            /* the app's limit while g_off */
static int z_lastdown;         /* the move in progress goes down */
static int mix_ph;             /* 0 off, 1 first move to Z low, 2 up, 3 down */
static unsigned mix_n;         /* strokes (up + down = 1) */
static uint64_t mix_end;       /* us: end of the mixing time (0 until the first arrival at Z low) */
static uint64_t mix_dur;       /* us */
static float z_tgt;            /* mm: target of the move in progress */
static uint64_t z_dead, z_fb;  /* us: give up on the stage; time+position fallback when "axis 0 is idle" is buffered */
static unsigned z_idle0, z_need, z_trig0, z_late, z_late_c;
static char z_msg[72] = "";

static void z_load(void)
{
    z_opt = 0;
}

/* the Z axis struct when it looks right, else 0 */
static uint32_t z_axis(double *mm_step)
{
    uint32_t p = HW(Z_PTR);
    double d;
    if (p < 0x100000u || p > 0x10000000u || (p & 3))
        return 0;
    d = *(volatile double *)(uintptr_t)(p + 0x18);
    if (!(d > 1e-4 && d < 1e-2) || HI(p + 0x3c) < 100000 || HI(p + 0x3c) > 2000000)
        return 0;
    *mm_step = d;
    return p;
}

/* NULL = the plate may move (down = the move goes down); else why not */
static const char *z_why_not(int down, double *pos_mm)
{
    double d;
    uint32_t p;
    if (!h_ok || !in_chitu)
        return "plate control not available";
    if (HW(H_PSTATE) == 10 || s_active)
        return "a print job is running";
    if (!(p = z_axis(&d)))
        return "Z axis not found";
    if (HB(p + 0x49) != 3 || !HB(p + 0x4a))
        return "Z is not homed";
    if (down && !HW(Z_ARMED))
        return "the foreign matter guard is not armed yet (about a minute after boot)";
    *pos_mm = HI(p + 0x50) * d;
    if (*pos_mm < -1 || *pos_mm > HI(p + 0x3c) * d + 1)
        return "Z position unknown";
    return NULL;
}

static void z_go(float mm, float speed, double from, int st)
{
    void (*move)(int, int, float, float) = (void (*)(int, int, float, float))(uintptr_t)Z_MOVE;
    double dist = from > mm ? from - mm : mm - from;
    if (z_late) {
        unsigned arr = lg_z_idle - z_late_c;
        z_late = arr >= z_late ? 0 : z_late - arr;
    }
    z_idle0 = lg_z_idle;
    z_need = 1 + z_late;
    z_trig0 = lg_z_trig;
    z_fb = now_us() + (uint64_t)((dist / speed * 1.1 + 3.0) * 1e6);
    z_dead = now_us() + (uint64_t)((dist / speed + 20.0) * 1e6);
    z_st = st;
    z_tgt = mm;
    z_lastdown = mm < from;
    snprintf(z_msg, sizeof z_msg, "%s %.0f mm", mm > from ? "going up to" : "going down to", (double)mm);
    move(0, 0, mm, speed);
}

/* ignore the foreign matter guard (only after a clean slow descent) / give the app's limit back */
static void guard_off(void)
{
    if (g_off)
        return;
    g_saved = (int)HI(Z_LIMIT);
    HI(Z_LIMIT) = Z_LIM_OFF;
    g_off = 1;
}

static void guard_restore(void)
{
    if (!g_off)
        return;
    if (HI(Z_LIMIT) == Z_LIM_OFF)             /* the user may have changed it meanwhile: then leave it */
        HI(Z_LIMIT) = (uint32_t)g_saved;
    g_off = 0;
}

/* stop the mixing (or any plate move of ours) at once and send the plate up to Z_END */
static void mix_stop(const char *why)
{
    double pos;
    const char *w;
    struct timespec ts = {0, 300000000};
    int was = mix_ph || z_st;
    guard_restore();
    mix_ph = 0;
    z_st = 0;
    if (!was)
        return;
    ((void (*)(int))(uintptr_t)Z_STOP)(0);
    nanosleep(&ts, NULL);                      /* the idle line of the stopped move must not count for the next one */
    z_late = 0;
    if ((w = z_why_not(0, &pos))) {
        snprintf(z_msg, sizeof z_msg, "stopped: %s", w);
        return;
    }
    if (pos < Z_END - 0.1) {
        z_go(Z_END, Z_MIX_SPD, pos, 5);
        snprintf(z_msg, sizeof z_msg, "%s: going up to %.0f mm", why, (double)Z_END);
    } else {
        snprintf(z_msg, sizeof z_msg, "%s", why);
    }
}

/* "mix MIN": MIN minutes of mixing, 0 = stop */
static void sgheat_mix_cmd(const char *c, char *res, size_t len)
{
    int min;
    double pos, d;
    uint32_t p;
    const char *why;
    if (!h_ok) {
        snprintf(res, len, "error: plate control not available");
        return;
    }
    if (!parse_int(&c, &min)) {
        snprintf(res, len, "error: bad mix command");
        return;
    }
    if (min == 0) {
        if (mix_ph)
            mix_stop("mixing stopped");
        return;
    }
    if (wt_busy) {
        snprintf(res, len, "error: a wait test is running");
        return;
    }
    if (mix_ph || z_st) {
        snprintf(res, len, "error: the plate is still moving");
        return;
    }
    if ((why = z_why_not(1, &pos)) || !(p = z_axis(&d))) {
        snprintf(res, len, "error: %s", why ? why : "Z axis not found");
        return;
    }
    if (z_pre_mm() + Z_MIX_SPAN > HI(p + 0x3c) * d - 0.5) {
        snprintf(res, len, "error: Z high (%.0f mm) is beyond the travel of the Z axis", (double)(z_pre_mm() + Z_MIX_SPAN));
        return;
    }
    mix_n = 0;
    mix_end = 0;
    mix_chk = 0;
    z_late = 0;
    mix_dur = (uint64_t)min * 60000000ull;
    if (pos > z_pre_mm() + 0.1 || pos < z_pre_mm() - 0.1) {
        mix_ph = 1;
        z_go(z_pre_mm(), pos > z_pre_mm() ? Z_CHK_SPD : Z_MIX_SPD, pos, 4);
    } else {
        mix_ph = 2;
        mix_end = now_us() + mix_dur;
        z_go(z_pre_mm() + Z_MIX_SPAN, Z_MIX_SPD, pos, 4);
    }
}

/* every 0.5 s from the writer thread: next stroke when the app says the axis is idle */
static void sgheat_tick(void)
{
    double pos;
    const char *why;
    if (g_off && (!mix_ph || HW(H_PSTATE) == 10 || s_active))
        guard_restore();
    if (!z_st)
        return;
    if (lg_z_trig != z_trig0) {
        mix_ph = 0;
        z_st = 0;
        snprintf(z_msg, sizeof z_msg, "stopped: the foreign matter guard tripped");
    } else if (HW(H_PSTATE) == 10 || s_active) {
        mix_ph = 0;
        z_st = 0;
        snprintf(z_msg, sizeof z_msg, "stopped: a print job started");
    } else {
        int done = 0;
        if (lg_z_idle - z_idle0 >= z_need) {
            z_late = 0;
            done = 1;
        } else if (now_us() > z_fb) {
            double d;
            uint32_t p = z_axis(&d);
            if (p) {
                double z = HI(p + 0x50) * d;
                if (z > (double)z_tgt - 0.05 && z < (double)z_tgt + 0.05) {
                    z_late++;
                    z_late_c = lg_z_idle;
                    done = 1;
                }
            }
        }
        if (done) {
            if (z_st == 5) {
                snprintf(z_msg, sizeof z_msg, "plate at %.0f mm", (double)z_tgt);
                z_st = 0;
            } else if ((why = z_why_not(1, &pos))) {
                mix_ph = 0;
                z_st = 0;
                snprintf(z_msg, sizeof z_msg, "stopped: %s", why);
            } else if (mix_ph == 1 || mix_ph == 3) {             /* at Z low */
                if (!mix_chk && z_lastdown) {                    /* the slow descent ended without a trip: no foreign matter */
                    mix_chk = 1;
                    guard_off();
                }
                if (mix_ph == 1)
                    mix_end = now_us() + mix_dur;
                else
                    mix_n++;
                if (now_us() >= mix_end) {
                    mix_ph = 0;
                    z_st = 0;
                    if (pos < Z_END - 0.1) {
                        z_go(Z_END, Z_MIX_SPD, pos, 5);
                        snprintf(z_msg, sizeof z_msg, "mixing done: going up to %.0f mm", (double)Z_END);
                    } else {
                        snprintf(z_msg, sizeof z_msg, "mixing done");
                    }
                } else {
                    mix_ph = 2;
                    z_go(z_pre_mm() + Z_MIX_SPAN, Z_MIX_SPD, pos, 4);
                }
            } else {                                              /* at Z high */
                mix_ph = 3;
                z_go(z_pre_mm(), mix_chk ? Z_MIX_SPD : Z_CHK_SPD, pos, 4);
            }
        } else if (now_us() > z_dead) {
            mix_ph = 0;
            z_st = 0;
            snprintf(z_msg, sizeof z_msg, "stopped: the move did not finish in time");
        }
    }
}

/* vat temperature for the CSV: 1 = valid */
/* 1 = the tank heater output is on right now (the app's "heat_control on" / "off" lines and a heater mode other than 0): the datalog columns heat_on */
static int sgheat_out(void)
{
    return h_heat && lg_heat_on && HW(H_DEV + 0x114) != 0;
}

static int sgheat_temp(double *c)
{
    float t;
    if (!h_heat || !HW(H_DEV))
        return 0;
    t = HF(H_DEV + 4);
    if (!(t > -40 && t < 150))
        return 0;
    *c = t;
    return 1;
}

/* "heat":{...} or "heat":null for live.json */
static int sgheat_json(char *buf, size_t len)
{
    double t;
    char ts[16] = "null";
    int mixleft;
    if (!h_ok)
        return snprintf(buf, len, ",\"heat\":null");
    mixleft = mix_ph == 1 ? -1 : mix_ph ? (int)(mix_end > now_us() ? (mix_end - now_us()) / 1000000 : 0) : 0;
    if (!h_heat)
        return snprintf(buf, len, ",\"heat\":{\"has_heater\":0,\"t\":null,\"sensor\":0,\"ready\":0,\"state\":0,\"on\":0,"
                        "\"printing\":%d,\"pre\":0,\"hp\":0,\"tpre\":0,\"tprint\":0,\"max\":0,"
                        "\"mixg\":%d,\"mix\":%d,\"mixleft\":%d,\"mixn\":%u,\"mixlo\":%.1f,\"mixhi\":%.1f,\"zmove\":%d,\"zmsg\":\"%s\"}",
                        HW(H_PSTATE) == 10, g_off, mix_ph, mixleft,
                        mix_n, (double)z_pre_mm(), (double)(z_pre_mm() + Z_MIX_SPAN), z_st, z_msg);
    if (sgheat_temp(&t))
        snprintf(ts, sizeof ts, "%.2f", t);
    return snprintf(buf, len, ",\"heat\":{\"has_heater\":1,\"t\":%s,\"sensor\":%u,\"ready\":%u,\"state\":%u,\"on\":%d,"
                    "\"printing\":%d,\"pre\":%u,\"hp\":%u,\"tpre\":%d,\"tprint\":%d,\"max\":%d,"
                    "\"mixg\":%d,\"mix\":%d,\"mixleft\":%d,\"mixn\":%u,\"mixlo\":%.1f,\"mixhi\":%.1f,\"zmove\":%d,\"zmsg\":\"%s\","
                    "\"hmode\":%d,\"hcont\":%d}",
                    ts, (unsigned)(HW(H_DEV) != 0), (unsigned)HB(H_DEV + 0x118),
                    (unsigned)HW(H_DEV + 0x114), lg_heat_on && HW(H_DEV + 0x114) != 0, HW(H_PSTATE) == 10, (unsigned)HB(H_UI + 0x15),
                    (unsigned)HB(H_UI + 0x14), (int)HI(H_MACH + 0x1a0), (int)HI(H_MACH + 0x198),
                    (int)HI(H_MACH + 0x194), g_off, mix_ph, mixleft,
                    mix_n, (double)z_pre_mm(), (double)(z_pre_mm() + Z_MIX_SPAN), z_st, z_msg, h_mode, h_cont);
}

static int parse_int(const char **p, int *v)
{
    const char *s = *p;
    while (*s == ' ')
        s++;
    if (*s < '0' || *s > '9')
        return 0;
    *v = (int)parse_u(s);
    while (*s >= '0' && *s <= '9')
        s++;
    *p = s;
    return 1;
}

/* resin profile temperatures (sgexpo.c sgexpo_temps, writer thread): the pre-heat / print targets become the profile's
 * (0 = that one is not set by the profile). Same limits as the "heat" command; saved with the app's own saver only when a
 * value changes. 1 = changed. */
static int sgheat_set_targets(int tpre, int tprint)
{
    int (*save_mach)(void) = (int (*)(void))(uintptr_t)H_SAVEMACH;
    int max, ch = 0;
    if (!h_heat)
        return 0;
    max = HI(H_MACH + 0x194);
    if (tpre > 0 && tpre >= H_TMIN && tpre <= H_TPREMAX && tpre < max && HI(H_MACH + 0x1a0) != tpre) {
        HI(H_MACH + 0x1a0) = tpre;
        ch = 1;
    }
    if (tprint > 0 && tprint >= H_TMIN && tprint <= H_TPRTMAX && tprint < max && HI(H_MACH + 0x198) != tprint) {
        HI(H_MACH + 0x198) = tprint;
        ch = 1;
    }
    if (ch)
        save_mach();
    return ch;
}

/* "P TPRE H TPRINT" -> res "ok" or "error: ..." */
static void sgheat_cmd(const char *c, char *res, size_t len)
{
    int pre, tpre, hp, tprint, max, cur_pre, zopt = -1;
    double t;
    void (*set_state)(int) = (void (*)(int))(uintptr_t)H_SETSTATE;
    int (*save_mach)(void) = (int (*)(void))(uintptr_t)H_SAVEMACH;
    int (*save_ui)(void) = (int (*)(void))(uintptr_t)H_SAVEUI;
    int save_u = 0;

    if (!h_heat) {
        snprintf(res, len, "error: heating not available (unknown app version or disabled)");
        return;
    }
    if (!parse_int(&c, &pre) || !parse_int(&c, &tpre) || !parse_int(&c, &hp) ||
        !parse_int(&c, &tprint) || pre > 1 || hp > 1) {
        snprintf(res, len, "error: bad heat command");
        return;
    }
    if (parse_int(&c, &zopt) && zopt > 1) {
        snprintf(res, len, "error: bad heat command");
        return;
    }
    max = HI(H_MACH + 0x194);
    if (tpre < H_TMIN || tpre > H_TPREMAX || tprint < H_TMIN || tprint > H_TPRTMAX ||
        tpre >= max || tprint >= max) {
        snprintf(res, len, "error: temperature out of range (pre-heat %d-%d C, print %d-%d C, "
                 "below the %d C limit)", H_TMIN, H_TPREMAX, H_TMIN, H_TPRTMAX, max);
        return;
    }
    cur_pre = HB(H_UI + 0x15);
    if (pre && !cur_pre) {                        /* the touch screen's checks */
        if (HW(H_PSTATE) == 10) {
            snprintf(res, len, "error: no pre-heat while printing");
            return;
        }
        if (!HW(H_DEV) || !sgheat_temp(&t)) {
            snprintf(res, len, "error: vat temperature sensor not found");
            return;
        }
        if (!HB(H_DEV + 0x118)) {
            snprintf(res, len, "error: vat heater not ready");
            return;
        }
        if (t >= max) {
            snprintf(res, len, "error: vat already at the %d C limit", max);
            return;
        }
    }
    /* all checked: apply */
    if (HI(H_MACH + 0x1a0) != tpre || HI(H_MACH + 0x198) != tprint) {
        HI(H_MACH + 0x1a0) = tpre;
        HI(H_MACH + 0x198) = tprint;
        if (save_mach() != 0)
            snprintf(res, len, "error: targets set, but saving machine_param_ref.bin failed");
    }
    if (HB(H_UI + 0x14) != hp) {
        HB(H_UI + 0x14) = (uint8_t)hp;
        save_u = 1;
    }
    if (pre && !cur_pre) {
        set_state(3);
        HB(H_UI + 0x15) = 1;
        save_u = 1;
    } else if (!pre && cur_pre) {
        if (HW(H_DEV + 0x114) == 3)               /* never stop the print heating */
            set_state(0);
        HB(H_UI + 0x15) = 0;
        save_u = 1;
    }
    if (!pre && mix_ph)                           /* pre-heat off ends the mixing */
        mix_stop("mixing stopped");
    if (save_u && save_ui() != 0)
        snprintf(res, len, "error: set, but saving ui_param_ref.bin failed");
}
