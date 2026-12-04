/*
 * sgfan.c - Smart UV cooling fan PWM controller (#included by sgtap.c).
 *
 * Drives the printer's hardware PWM cooling fan (12K: SoC PWM1 ch 2; 16K: FPGA SPI PWM ch 3)
 * based on the live UV LED thermistor reading (SG_UV_TEMP) using chitu's own pwm_set/pwm_get
 * and mirrors the duty (0..255) into live RAM SG_MACH + SG_MS_FAN_PWM (never saved to flash)
 * so chitu's per-layer fan_ctrl() calls never fight our speed setting.
 *
 * OFF by default. Disabled completely if /customer/mod/sgfan_disable exists or if any
 * machine-code signature word in fan_sig_target[] differs from the running chitu binary.
 *
 * Safety:
 *   - Hard thermal failsafe: if UV temp >= fan_tsafe (default 45 C) or sensor reading is
 *     invalid (< 5 C, > 120 C, or NaN), forces 100% PWM immediately regardless of max_pct.
 *   - Minimum speed while printing is clamped to >= 20% so air always moves under the LCD.
 *   - Kickstart: drives 100% for 1 tick (0.5 s) when spinning up from 0% to < 60%.
 *   - Turning Smart Fan OFF immediately restores the original stock SG_MACH + SG_MS_FAN_PWM.
 */

#define FAN_DIS "/customer/mod/sgfan_disable"
#define FAN_PWM_HZ    25000                   /* 25 kHz ultrasonic PWM: eliminates 200 Hz coil whine */
#define FAN_CD_MAX_US (300ULL * 1000000ULL)   /* 5 min max post-print cooldown */
#define FAN_TEST_US   (10ULL * 1000000ULL)    /* 10 s auto-off idle fan test */

static int fan_ok = -1;            /* -1 unchecked, 0 disabled/mismatch, 1 ready */
static int fan_en = 0;             /* 0 = OFF (stock default), 1 = Smart Fan ON */
static int fan_min = 40;           /* % while printing at/below t_low (20..100) */
static int fan_max = 100;          /* % while printing at/above t_high (min..100) */
static int fan_tlo = 32;           /* degC ramp start (20..45) */
static int fan_thi = 42;           /* degC ramp end (t_low+2..55) */
static int fan_tsafe = 45;         /* degC hard failsafe 100% (t_high..65) */
static int fan_cd = 1;             /* 1 = post-print cooldown to t_low - 2 C */

static int fan_orig_mach = -1;     /* saved stock SG_MACH + SG_MS_FAN_PWM (0..255) */
#if SG_DSP_PWM_FREQ
static int fan_orig_hz = -1;       /* saved stock fan PWM frequency Hz (typically 200) */
#endif
static int fan_hz_set = 0;         /* 1 = ultrasonic FAN_PWM_HZ currently applied */
static int fan_mach_dirty = 0;     /* 1 = we modified live SG_MACH + SG_MS_FAN_PWM */
static int fan_we_drove = 0;       /* 1 = we actively set fan PWM > 0 */
static int fan_applied = -1;       /* last PWM % we applied */
static int fan_target = 0;         /* computed target PWM % */
static int fan_cur_pct = 0;        /* live PWM % read from pwm_get() */
static float fan_uv_temp = 0.0f;   /* live UV LED temp degC */
static int fan_fs = 0;             /* 1 = thermal/sensor failsafe active */
static int fan_was_print = 0;      /* 1 = saw active print, eligible for cooldown */
static uint64_t fan_cd_until = 0;  /* monotonic us deadline for cooldown */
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
    if (fan_min < 20) fan_min = 20;
    if (fan_min > 100) fan_min = 100;
    if (fan_max < fan_min) fan_max = fan_min;
    if (fan_max > 100) fan_max = 100;
    if (fan_tlo < 20) fan_tlo = 20;
    if (fan_tlo > 45) fan_tlo = 45;
    if (fan_thi < fan_tlo + 2) fan_thi = fan_tlo + 2;
    if (fan_thi > 55) fan_thi = 55;
    if (fan_tsafe < fan_thi) fan_tsafe = fan_thi;
    if (fan_tsafe > 65) fan_tsafe = 65;
    if (fan_cd != 0) fan_cd = 1;
}

static void fan_load_cfg(void)
{
    char path[160], buf[128];
    const char *p;
    int v[7];
    snprintf(path, sizeof path, "%s/FAN", sg_csvdir);
    if (read_small(path, buf, sizeof buf) < 0)
        return;
    p = buf;
    for (int i = 0; i < 7; i++) {
        if (!fan_parse_int(&p, &v[i]))
            return;
    }
    fan_en = v[0];
    fan_min = v[1];
    fan_max = v[2];
    fan_tlo = v[3];
    fan_thi = v[4];
    fan_tsafe = v[5];
    fan_cd = v[6];
    fan_clamp_cfg();
}

static void fan_save_cfg(void)
{
    char path[160], tmp[168], line[96];
    int fd, n;
    snprintf(path, sizeof path, "%s/FAN", sg_csvdir);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    mkdir(sg_csvdir, 0755);
    n = snprintf(line, sizeof line, "%d %d %d %d %d %d %d\n",
                 fan_en, fan_min, fan_max, fan_tlo, fan_thi, fan_tsafe, fan_cd);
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

static void fan_hw_freq(int ultrasonic)
{
#if SG_DSP_PWM_FREQ
    if (!fan_check_sig() || SG_READONLY)
        return;
    if (ultrasonic) {
        if (!fan_hz_set) {
            if (fan_orig_hz < 0) {
                int32_t h = *(const volatile int32_t *)(uintptr_t)(SG_MACH + SG_MS_FAN_FREQ);
                fan_orig_hz = (h >= 50 && h <= 50000) ? (int)h : 200;
            }
            ((int (*)(int, int))(uintptr_t)SG_DSP_PWM_FREQ)(SG_PWM_FAN_CH, FAN_PWM_HZ);
            fan_hz_set = 1;
        }
    } else if (fan_hz_set) {
        int hz = fan_orig_hz > 0 ? fan_orig_hz : 200;
        ((int (*)(int, int))(uintptr_t)SG_DSP_PWM_FREQ)(SG_PWM_FAN_CH, hz);
        fan_hz_set = 0;
    }
#else
    (void)ultrasonic;
#endif
}

static void fan_hw_set(int pct)
{
    if (!fan_check_sig() || SG_READONLY)
        return;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    ((int (*)(int, int))(uintptr_t)SG_DSP_PWM)(SG_PWM_FAN_CH, pct);
}

static void fan_mach_set(int pct)
{
    volatile int32_t *mp;
    if (!fan_check_sig() || SG_READONLY)
        return;
    mp = (volatile int32_t *)(uintptr_t)(SG_MACH + SG_MS_FAN_PWM);
    if (fan_orig_mach < 0) {
        int32_t cur = *mp;
        fan_orig_mach = (cur >= 1 && cur <= 255) ? (int)cur : 255;
    }
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    *mp = (int32_t)((pct * 255 + 50) / 100);
    fan_mach_dirty = 1;
}

static void fan_restore_stock(int printing)
{
    if (fan_mach_dirty && fan_orig_mach >= 0 && !SG_READONLY) {
        *(volatile int32_t *)(uintptr_t)(SG_MACH + SG_MS_FAN_PWM) = (int32_t)fan_orig_mach;
        fan_mach_dirty = 0;
    }
    fan_hw_freq(0);
    if (fan_we_drove) {
        if (printing) {
            int pct = fan_orig_mach > 0 ? (fan_orig_mach * 100 + 127) / 255 : 100;
            fan_hw_set(pct);
        } else {
            fan_hw_set(0);
        }
        fan_we_drove = 0;
    }
    fan_applied = -1;
    fan_kick_ticks = 0;
    fan_cd_until = 0;
    fan_was_print = 0;
}

static void sgfan_init(void)
{
    fan_check_sig();
    fan_load_cfg();
}

static void sgfan_tick(void)
{
    uint64_t now;
    int printing, cur, tgt, apply, valid_t;
    float t;

    if (!fan_check_sig()) {
        fan_state = "disabled";
        return;
    }

    now = now_us();
    t = *(const volatile float *)(uintptr_t)SG_UV_TEMP;
    fan_uv_temp = t;
    cur = fan_hw_get();
    if (cur < 0) cur = 0;
    if (cur > 100) cur = 100;
    fan_cur_pct = cur;
    printing = (*(const volatile uint32_t *)(uintptr_t)SG_PSTATE == 10u) || s_active;
    valid_t = (t >= 5.0f && t <= 120.0f);

    /* Idle 10 s manual test takes precedence only while not printing */
    if (fan_test_pct > 0) {
        if (printing || now >= fan_test_until) {
            fan_test_pct = 0;
            fan_test_until = 0;
            if (!printing && !fan_en) {
                fan_hw_set(0);
                fan_cur_pct = 0;
                fan_we_drove = 0;
            }
            fan_applied = -1;
        } else {
            fan_hw_freq(1);
            fan_target = fan_test_pct;
            fan_fs = 0;
            fan_state = "test";
            if (cur == 0 && fan_test_pct < 60 && fan_kick_ticks == 0 && fan_applied <= 0) {
                fan_kick_ticks = 1;
                fan_hw_set(100);
                fan_cur_pct = 100;
                fan_applied = 100;
                fan_we_drove = 1;
            } else {
                if (fan_kick_ticks > 0)
                    fan_kick_ticks--;
                if (fan_applied != fan_test_pct || cur != fan_test_pct) {
                    fan_hw_set(fan_test_pct);
                    fan_cur_pct = fan_test_pct;
                    fan_applied = fan_test_pct;
                    fan_we_drove = 1;
                }
            }
            return;
        }
    }

    if (!fan_en) {
        fan_fs = 0;
        fan_target = cur;
        fan_state = "off";
        if (fan_mach_dirty || fan_we_drove || fan_hz_set)
            fan_restore_stock(printing);
        return;
    }

    /* Smart Fan active: switch SoC PWM1 to 25 kHz ultrasonic (zero coil whine) */
    fan_hw_freq(1);
    if (printing) {
        fan_was_print = 1;
        fan_cd_until = 0;
        if (!valid_t || t >= (float)fan_tsafe) {
            fan_fs = 1;
            tgt = 100;
            fan_state = "failsafe";
        } else {
            fan_fs = 0;
            if (t <= (float)fan_tlo) {
                tgt = fan_min;
            } else if (t >= (float)fan_thi) {
                tgt = fan_max;
            } else {
                float frac = (t - (float)fan_tlo) / (float)(fan_thi - fan_tlo);
                tgt = fan_min + (int)(frac * (float)(fan_max - fan_min) + 0.5f);
            }
            fan_state = "auto";
        }
    } else {
        /* Idle */
        if (valid_t && t >= (float)fan_tsafe) {
            fan_fs = 1;
            tgt = 100;
            fan_state = "failsafe";
        } else {
            fan_fs = 0;
            if (fan_cd && fan_was_print) {
                if (!fan_cd_until)
                    fan_cd_until = now + FAN_CD_MAX_US;
                if (valid_t && t > (float)(fan_tlo - 2) && now < fan_cd_until) {
                    tgt = fan_min;
                    fan_state = "cooldown";
                } else {
                    fan_was_print = 0;
                    fan_cd_until = 0;
                    tgt = 0;
                    fan_state = "idle";
                }
            } else {
                fan_was_print = 0;
                fan_cd_until = 0;
                tgt = 0;
                fan_state = "idle";
            }
        }
    }

    fan_target = tgt;
    /* Keep SG_MACH + SG_MS_FAN_PWM synced while enabled so chitu's layer hooks never spike to 100% */
    fan_mach_set(tgt > 0 ? tgt : fan_min);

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

    /* Hysteresis: avoid tiny 1% jitter unless crossing 0/100 or hardware drifted */
    int diff = apply - fan_applied;
    if (diff < 0) diff = -diff;
    if (fan_applied < 0 || apply == 100 || diff >= 2 || cur != fan_applied) {
        fan_hw_set(apply);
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
        int v[7];
        for (int i = 0; i < 7; i++) {
            if (!fan_parse_int(&p, &v[i])) {
                snprintf(res, rlen, "error: fan set needs 7 ints");
                return;
            }
        }
        fan_en = v[0];
        fan_min = v[1];
        fan_max = v[2];
        fan_tlo = v[3];
        fan_thi = v[4];
        fan_tsafe = v[5];
        fan_cd = v[6];
        fan_clamp_cfg();
        fan_save_cfg();
        if (!fan_en) {
            int printing = (*(const volatile uint32_t *)(uintptr_t)SG_PSTATE == 10u) || s_active;
            fan_restore_stock(printing);
        } else {
            fan_applied = -1;
        }
        snprintf(res, rlen, "ok: fan %s (%d-%d%% @ %d-%dC, safe %dC, cd %d)",
                 fan_en ? "on" : "off", fan_min, fan_max, fan_tlo, fan_thi, fan_tsafe, fan_cd);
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
            fan_hw_set(0);
            fan_cur_pct = 0;
            fan_we_drove = 0;
            fan_applied = 0;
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

static int sgfan_json(char *buf, size_t len)
{
    int valid_t = (fan_uv_temp >= -20.0f && fan_uv_temp <= 150.0f);
    int test_rem = 0;
    if (fan_test_pct > 0) {
        uint64_t now = now_us();
        if (fan_test_until > now)
            test_rem = (int)((fan_test_until - now + 999999ULL) / 1000000ULL);
    }
    return snprintf(buf, len,
                    ",\"fan\":{\"ok\":%d,\"en\":%d,\"pct\":%d,\"target\":%d,\"uv\":%.1f,"
                    "\"min\":%d,\"max\":%d,\"tlo\":%d,\"thi\":%d,\"tsafe\":%d,\"cd\":%d,"
                    "\"state\":\"%s\",\"fs\":%d,\"test\":%d}",
                    fan_ok == 1 ? 1 : 0, fan_en, fan_cur_pct, fan_target,
                    valid_t ? (double)fan_uv_temp : 0.0,
                    fan_min, fan_max, fan_tlo, fan_thi, fan_tsafe, fan_cd,
                    fan_state, fan_fs, test_rem);
}
