/*
 * sgfan.c - Manual cooling fan PWM speed controller (#included by sgtap.c).
 *
 * Drives the printer's hardware PWM cooling fan (12K: SoC PWM1 ch 2; 16K: FPGA SPI PWM ch 3)
 * at a user-selected manual speed (20..100%) using 25 kHz ultrasonic PWM to avoid 200 Hz
 * coil whine, and mirrors the duty (0..255) into live RAM SG_MACH + SG_MS_FAN_PWM (never
 * saved to flash) so chitu's per-layer fan_ctrl() calls never fight our speed setting.
 *
 * OFF by default. Disabled completely if /customer/mod/sgfan_disable exists or if any
 * machine-code signature word in fan_sig_target[] differs from the running chitu binary.
 *
 * Behavior:
 *   - OFF (default): stock chitu fan control (100% during print, 0% idle). Turning manual
 *     mode OFF cleanly restores SG_MACH + SG_MS_FAN_PWM, stock PWM frequency, and stock
 *     duty via 0 -> period -> duty so the PWM hardware never glitches or whines.
 *   - ON (manual): runs at fan_speed (20..100%) while printing, 0% while idle.
 *   - Kickstart: drives 100% for 1 tick (0.5 s) when spinning up from 0% to < 60%.
 *   - Idle test: 10 s auto-off manual test while not printing.
 */

#define FAN_DIS        "/customer/mod/sgfan_disable"
#define FAN_PWM_HZ     25000                  /* 25 kHz ultrasonic PWM: eliminates 200 Hz coil whine */
#define FAN_STOCK_MACH 255                    /* stock SG_MACH + SG_MS_FAN_PWM = 255 (100%) */
#define FAN_TEST_US    (10ULL * 1000000ULL)   /* 10 s auto-off idle fan test */

static int fan_ok = -1;            /* -1 unchecked, 0 disabled/mismatch, 1 ready */
static int fan_en = 0;             /* 0 = OFF (stock default), 1 = Manual speed ON */
static int fan_speed = 60;         /* manual speed % while printing (20..100) */

#if SG_DSP_PWM_FREQ
static int fan_orig_hz = -1;       /* saved stock fan PWM frequency Hz (typically 200) */
#endif
static int fan_hz_set = 0;         /* 1 = ultrasonic FAN_PWM_HZ currently applied */
static int fan_mach_dirty = 0;     /* 1 = we modified live SG_MACH + SG_MS_FAN_PWM */
static int fan_healed = 0;         /* 1 = verified/healed poisoned SG_MACH + SG_MS_FAN_PWM */
static int fan_we_drove = 0;       /* 1 = we actively drove fan PWM */
static int fan_applied = -1;       /* last PWM % we applied */
static int fan_cur_pct = 0;        /* live PWM % read from pwm_get() */
static int fan_kick_ticks = 0;     /* remaining kickstart ticks at 100% */
static int fan_test_pct = 0;       /* idle test PWM % (0 = inactive) */
static uint64_t fan_test_until = 0;/* monotonic us deadline for idle test */
static const char *fan_state = "off";

static int fan_check_sig(void)
{
    if (fan_ok >= 0)
        return fan_ok;
    if (!in_chitu || access(FAN_DIS, F_OK) == 0) {
        fan_ok = 0;
        return 0;
    }
    for (size_t i = 0; i < sizeof fan_sig_target / sizeof fan_sig_target[0]; i++) {
        if (*(const volatile uint32_t *)(uintptr_t)fan_sig_target[i].a != fan_sig_target[i].w) {
            fan_ok = 0;
            return 0;
        }
    }
    fan_ok = 1;
    return 1;
}

static int fan_parse_int(const char **sp, int *out)
{
    const char *p = *sp;
    int neg = 0, val = 0, any = 0;
    while (*p == ' ' || *p == '\t')
        p++;
    if (*p == '-') {
        neg = 1;
        p++;
    } else if (*p == '+') {
        p++;
    }
    while (*p >= '0' && *p <= '9') {
        if (val < 100000)
            val = val * 10 + (*p - '0');
        any = 1;
        p++;
    }
    if (!any)
        return 0;
    *out = neg ? -val : val;
    *sp = p;
    return 1;
}

static void fan_clamp_cfg(void)
{
    if (fan_en != 0) fan_en = 1;
    if (fan_speed < 20) fan_speed = 20;
    if (fan_speed > 100) fan_speed = 100;
}

static void fan_load_cfg(void)
{
    char path[160], buf[128];
    const char *p;
    int en, spd;
    snprintf(path, sizeof path, "%s/FAN", sg_csvdir);
    if (read_small(path, buf, sizeof buf) < 0)
        return;
    p = buf;
    /* Reads both new "en speed" and legacy 7-int "en min max ..." files */
    if (!fan_parse_int(&p, &en) || !fan_parse_int(&p, &spd))
        return;
    fan_en = en;
    fan_speed = spd;
    fan_clamp_cfg();
}

static void fan_save_cfg(void)
{
    char path[160], tmp[168], line[48];
    int fd, n;
    snprintf(path, sizeof path, "%s/FAN", sg_csvdir);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    mkdir(sg_csvdir, 0755);
    n = snprintf(line, sizeof line, "%d %d\n", fan_en, fan_speed);
    fd = real_open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0)
        return;
    if (real_write(fd, line, (size_t)n) != n)
        n = -1;
    fsync(fd);
    real_close(fd);
    if (n > 0)
        rename(tmp, path);
}

static int fan_hw_get(void)
{
    if (!fan_check_sig())
        return 0;
    return ((int (*)(int))(uintptr_t)SG_DSP_PWM_GET)(SG_PWM_FAN_CH);
}

static void fan_hw_set(int pct)
{
    if (!fan_check_sig() || SG_READONLY)
        return;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    ((int (*)(int, int))(uintptr_t)SG_DSP_PWM)(SG_PWM_FAN_CH, pct);
}

#if SG_DSP_PWM_FREQ
/*
 * Atomically switch PWM frequency and duty via 0 -> period -> duty.
 * On SigmaStar sstar_pwm, changing period while duty > 0 leaves REG_PWM_DUTY
 * holding the old tick count against the new period (and if new_pct == old_pct,
 * sysfs skips reprogramming duty_cycle), causing loud 200 Hz whine.
 */
static void fan_hw_set_freq_duty(int hz, int pct)
{
    if (!fan_check_sig() || SG_READONLY)
        return;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    fan_hw_set(0);
    ((int (*)(int, int))(uintptr_t)SG_DSP_PWM_FREQ)(SG_PWM_FAN_CH, hz);
    fan_hw_set(pct);
}
#endif

static void fan_hw_ensure_ultrasonic(int pct)
{
#if SG_DSP_PWM_FREQ
    if (!fan_check_sig() || SG_READONLY)
        return;
    if (!fan_hz_set) {
        if (fan_orig_hz < 0) {
            int32_t h = *(const volatile int32_t *)(uintptr_t)(SG_MACH + SG_MS_FAN_FREQ);
            fan_orig_hz = (h >= 50 && h <= 50000) ? (int)h : 200;
        }
        fan_hw_set_freq_duty(FAN_PWM_HZ, pct);
        fan_hz_set = 1;
        return;
    }
#endif
    fan_hw_set(pct);
}

static void fan_mach_set(int pct)
{
    volatile int32_t *mp;
    if (!fan_check_sig() || SG_READONLY)
        return;
    mp = (volatile int32_t *)(uintptr_t)(SG_MACH + SG_MS_FAN_PWM);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    *mp = (int32_t)((pct * 255 + 50) / 100);
    fan_mach_dirty = 1;
}

static void fan_save_stock_mach(void)
{
    if (SG_READONLY)
        return;
    *(volatile int32_t *)(uintptr_t)(SG_MACH + SG_MS_FAN_PWM) = FAN_STOCK_MACH;
    if (h_ok)
        ((int (*)(void))(uintptr_t)SG_SAVE_MACH)();
}

static void fan_restore_stock(int printing)
{
    int stock_pct = printing ? 100 : 0;
    int need_save = fan_mach_dirty;

    if (!SG_READONLY) {
        volatile int32_t *mp = (volatile int32_t *)(uintptr_t)(SG_MACH + SG_MS_FAN_PWM);
        if (*mp != FAN_STOCK_MACH)
            need_save = 1;
        *mp = FAN_STOCK_MACH;
        fan_mach_dirty = 0;
        if (need_save && h_ok)
            ((int (*)(void))(uintptr_t)SG_SAVE_MACH)();
    }

#if SG_DSP_PWM_FREQ
    if (fan_hz_set) {
        int hz = fan_orig_hz > 0 ? fan_orig_hz : 200;
        fan_hw_set_freq_duty(hz, stock_pct);
        fan_hz_set = 0;
        fan_cur_pct = stock_pct;
        fan_we_drove = 0;
    } else
#endif
    if (fan_we_drove || (printing && fan_cur_pct != 100)) {
        fan_hw_set(stock_pct);
        fan_cur_pct = stock_pct;
        fan_we_drove = 0;
    }

    fan_applied = -1;
    fan_kick_ticks = 0;
    fan_healed = 1;
}

static int fan_loaded;

static void sgfan_init(void)
{
    fan_check_sig();
    if (access(sg_csvdir, F_OK) == 0) {
        fan_load_cfg();
        fan_loaded = 1;
    }
}

static void sgfan_tick(void)
{
    uint64_t now;
    int printing, cur, tgt, apply;

    if (!fan_loaded && access(sg_csvdir, F_OK) == 0) {
        fan_load_cfg();
        fan_loaded = 1;
    }
    if (!fan_check_sig()) {
        fan_state = "disabled";
        return;
    }

    now = now_us();
    cur = fan_hw_get();
    if (cur < 0) cur = 0;
    if (cur > 100) cur = 100;
    fan_cur_pct = cur;
    printing = (*(const volatile uint32_t *)(uintptr_t)SG_PSTATE == 10u) || s_active;

    /* Idle 10 s manual test takes precedence only while not printing */
    if (fan_test_pct > 0) {
        if (printing || now >= fan_test_until) {
            fan_test_pct = 0;
            fan_test_until = 0;
            if (!fan_en) {
                fan_restore_stock(printing);
            } else {
                fan_applied = -1;
            }
        } else {
            fan_state = "test";
            if (cur == 0 && fan_test_pct < 60 && fan_kick_ticks == 0 && fan_applied <= 0) {
                fan_kick_ticks = 1;
                fan_hw_ensure_ultrasonic(100);
                fan_cur_pct = 100;
                fan_applied = 100;
                fan_we_drove = 1;
            } else {
                if (fan_kick_ticks > 0)
                    fan_kick_ticks--;
                if (!fan_hz_set || fan_applied != fan_test_pct || cur != fan_test_pct) {
                    fan_hw_ensure_ultrasonic(fan_test_pct);
                    fan_cur_pct = fan_test_pct;
                    fan_applied = fan_test_pct;
                    fan_we_drove = 1;
                }
            }
            return;
        }
    }

    if (!fan_en) {
        fan_state = "off";
        if (fan_mach_dirty || fan_we_drove || fan_hz_set) {
            fan_restore_stock(printing);
        } else if (!fan_healed && !SG_READONLY) {
            /* Heal machine_param_ref.bin if a previous build saved a dimmed SG_MS_FAN_PWM to flash */
            volatile int32_t *mp = (volatile int32_t *)(uintptr_t)(SG_MACH + SG_MS_FAN_PWM);
            if (*mp != FAN_STOCK_MACH) {
                fan_save_stock_mach();
                if (printing) {
                    fan_hw_set(100);
                    fan_cur_pct = 100;
                }
            }
            fan_healed = 1;
        }
        return;
    }

    /* Manual mode active */
    if (printing) {
        tgt = fan_speed;
        fan_state = "manual";
    } else {
        tgt = 0;
        fan_state = "idle";
    }

    /* Keep SG_MACH + SG_MS_FAN_PWM synced while enabled so chitu's layer hooks never spike to 100% */
    fan_mach_set(fan_speed);

    if (tgt == 0) {
        fan_kick_ticks = 0;
        if (fan_we_drove || cur != 0) {
            fan_hw_set(0);
            fan_cur_pct = 0;
            fan_we_drove = 0;
        }
        fan_applied = 0;
        return;
    }

    /* Kickstart when spinning up from 0% to a low duty cycle (< 60%) */
    apply = tgt;
    if (cur == 0 && fan_applied <= 0 && tgt < 60 && fan_kick_ticks == 0) {
        fan_kick_ticks = 1;
        apply = 100;
        fan_state = "kick";
    } else if (fan_kick_ticks > 0) {
        fan_kick_ticks--;
    }

    if (!fan_hz_set || fan_applied != apply || cur != apply) {
        fan_hw_ensure_ultrasonic(apply);
        fan_cur_pct = apply;
        fan_applied = apply;
        fan_we_drove = 1;
    }
}

static void sgfan_cmd(const char *arg, char *res, size_t rlen)
{
    if (!fan_check_sig()) {
        snprintf(res, rlen, "error: fan control unavailable");
        return;
    }
    if (strncmp(arg, "set ", 4) == 0) {
        const char *p = arg + 4;
        int en, spd;
        /* Accepts both "fan set <en> <speed>" and legacy 7-int "fan set <en> <min> ..." */
        if (!fan_parse_int(&p, &en) || !fan_parse_int(&p, &spd)) {
            snprintf(res, rlen, "error: fan set <0|1> <20..100>");
            return;
        }
        fan_en = en;
        fan_speed = spd;
        fan_clamp_cfg();
        fan_loaded = 1;
        fan_save_cfg();
        if (!fan_en) {
            int printing = (*(const volatile uint32_t *)(uintptr_t)SG_PSTATE == 10u) || s_active;
            fan_restore_stock(printing);
        } else {
            fan_applied = -1;
        }
        snprintf(res, rlen, "ok: fan %s (%d%%)", fan_en ? "manual" : "off", fan_speed);
    } else if (strncmp(arg, "test ", 5) == 0) {
        const char *p = arg + 5;
        int pct = 0;
        int printing = (*(const volatile uint32_t *)(uintptr_t)SG_PSTATE == 10u) || s_active;
        if (!fan_parse_int(&p, &pct) || pct < 0 || pct > 100) {
            snprintf(res, rlen, "error: fan test 0..100");
            return;
        }
        if (printing) {
            snprintf(res, rlen, "error: cannot test fan while printing");
            return;
        }
        if (pct == 0) {
            fan_test_pct = 0;
            fan_test_until = 0;
            if (!fan_en) {
                fan_restore_stock(0);
            } else {
                fan_hw_set(0);
                fan_cur_pct = 0;
                fan_we_drove = 0;
                fan_applied = 0;
            }
            snprintf(res, rlen, "ok: fan test stopped");
        } else {
            fan_test_pct = pct;
            fan_test_until = now_us() + FAN_TEST_US;
            fan_applied = -1;
            snprintf(res, rlen, "ok: fan test %d%% (10s)", pct);
        }
    } else {
        snprintf(res, rlen, "error: unknown fan command");
    }
}

static void sgfan_get(int v[7])
{
    v[0] = fan_en;
    v[1] = fan_speed;
    v[2] = fan_speed;
    v[3] = 32;
    v[4] = 42;
    v[5] = 45;
    v[6] = 0;
}

static int sgfan_json(char *buf, size_t len)
{
    int test_rem = 0;
    if (fan_test_pct > 0) {
        uint64_t now = now_us();
        if (fan_test_until > now)
            test_rem = (int)((fan_test_until - now + 999999ULL) / 1000000ULL);
    }
    return snprintf(buf, len,
                    ",\"fan\":{\"ok\":%d,\"en\":%d,\"pct\":%d,\"speed\":%d,\"state\":\"%s\",\"test\":%d}",
                    fan_ok == 1 ? 1 : 0, fan_en, fan_cur_pct, fan_speed, fan_state, test_rem);
}
