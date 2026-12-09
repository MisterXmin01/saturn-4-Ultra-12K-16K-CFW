/*
 * sgui.c - touch-screen actions from the dashboard. #included by sgtap.c after sgsys.c; writer thread only
 * (commands from sgweb.c run_cmd, sgui_tick every 0.5 s).
 *
 * "finok": the OK button of the end-of-print popup ("Print complete" / "Print stopped") without touching the screen.
 *   How the app does it itself (16K V1.5.9 / V1.5.7B, same code on both): the popups' handlers 0x3df34 (finished) and 0x3ee6c
 *   (stopping / stopped) test the byte SG_FIN_FLAG on every UI tick (event 0x33); when it is 1 they clear it and send
 *   LV_EVENT_CLICKED (7) to their own OK button (lv_event_send 0xece38, widget 7). The OK handler then does what a tap does:
 *   back to the home page (ui_goto 3), print info reset, the print page's exit frees the print struct. The app sets the flag
 *   itself (0x457cc) when a new print is started remotely while a popup is still up ("[app] clear msg box flag", 0x1a81c).
 *   So we only set that byte, and only when the popup is up: UI page 10 (print page) and the reported print status
 *   SG_RTM_ST = 9 (set by the finished popup) or 8 (set by the stopped popup). Nothing else is written.
 *   Other popups test the same flag (the stop tip 0x3661c clicks "stop"): a flag that is not taken within FIN_TIMEOUT_US is
 *   cleared again, so it can never act on a later popup.
 * "light 0|1": the camera / indicator light, the same as the switch on the touch screen (and the app's remote "light
 *   control" handler 0xb2310 = Rev B 0xb2440): ui setting indicate_light_switch (SG_UI+0x13), save_ui_params, PWM channels
 *   2 and 5 to 100 / 0 %, the status note 0x7fb10. Port of upstream PR #2 (sgjog.c light), checked against both 16K apps.
 * "sound 0|1": the touch-screen sound switch (beep_switch, SG_UI+0x12) + save_ui_params, as the settings page does.
 * live.json "ui":{"ok":1,"page":N,"st":S,"fin":0|1 (OK possible now),"pend":0|1,"light":0|1,"sound":0|1} or "ui":null.
 * Kill switch /customer/mod/sgui_disable. 12K: no addresses yet (module off, command refused).
 */
#define FIN_TIMEOUT_US 3000000ull

static int ui_ok = -1;                 /* -1 = not checked yet */
static int ui_pend __attribute__((unused));                  /* we set the flag */
static uint64_t ui_pend_t0 __attribute__((unused));
static char ui_note[64] __attribute__((unused));   /* unused on 12K (no popup addresses) */

static int sgui_check(void)
{
#ifdef SG_FIN_FLAG
    if (ui_ok >= 0)
        return ui_ok;
    ui_ok = 0;
    if (!in_chitu || access("/customer/mod/sgui_disable", F_OK) == 0)
        return 0;
    for (unsigned i = 0; i < sizeof ui_sig_target / sizeof ui_sig_target[0]; i++)
        if (HW(ui_sig_target[i].a) != ui_sig_target[i].w)
            return 0;
    ui_ok = 1;
    return 1;
#else
    ui_ok = 0;
    return 0;
#endif
}

__attribute__((unused)) static int sgui_fin_possible(void)
{
#ifdef SG_FIN_FLAG
    int st = HI(SG_RTM_ST);
    return HI(SG_PSTATE) == 10 && (st == 8 || st == 9);
#else
    return 0;
#endif
}

#ifdef SG_LT_PWM
static int lt_ok = -1;
static int sgui_lt_check(void)
{
    if (lt_ok < 0) {
        lt_ok = sgui_check();
        for (unsigned i = 0; lt_ok && i < sizeof lt_sig_target / sizeof lt_sig_target[0]; i++)
            if (HW(lt_sig_target[i].a) != lt_sig_target[i].w)
                lt_ok = 0;
    }
    return lt_ok;
}
#endif

/* "light 0|1", "sound 0|1" */
static void sgui_switch_cmd(const char *c, char *res, size_t len)
{
    int light = strncmp(c, "light ", 6) == 0, v = c[6] - '0';
    if (!light && strncmp(c, "sound ", 6) != 0) {
        snprintf(res, len, "error: unknown ui command");
        return;
    }
    if ((v != 0 && v != 1) || c[7]) {
        snprintf(res, len, "error: use 0 or 1");
        return;
    }
#ifdef SG_LT_PWM
    if (!sgui_lt_check()) {
        snprintf(res, len, "error: not available with this firmware");
        return;
    }
    if (SG_READONLY) {
        snprintf(res, len, "ok: read-only build, nothing written");
        return;
    }
    HB(SG_UI + (light ? 0x13u : 0x12u)) = (uint8_t)v;
    if (((int (*)(void))(uintptr_t)SG_SAVE_UI)() != 0)
        snprintf(res, len, "error: set, but saving ui_param_ref.bin failed");
    else
        snprintf(res, len, "ok: %s %s", light ? "light" : "sound", v ? "on" : "off");
    if (light) {
        int (*pwm)(int, int) = (int (*)(int, int))(uintptr_t)SG_LT_PWM;
        pwm(2, v ? 100 : 0);
        pwm(5, v ? 100 : 0);
        ((void (*)(int))(uintptr_t)SG_LT_NOTE)(v);
    }
#else
    snprintf(res, len, "error: not available with this firmware");
#endif
}

static void sgui_cmd(const char *c, char *res, size_t len)
{
    if (strncmp(c, "light ", 6) == 0 || strncmp(c, "sound ", 6) == 0) {
        sgui_switch_cmd(c, res, len);
        return;
    }
    if (strcmp(c, "finok") != 0) {
        snprintf(res, len, "error: unknown ui command");
        return;
    }
    if (!sgui_check()) {
        snprintf(res, len, "error: not available with this firmware");
        return;
    }
#ifdef SG_FIN_FLAG
    if (!sgui_fin_possible()) {
        snprintf(res, len, "error: no finished or stopped screen is shown");
        return;
    }
    if (!SG_READONLY)
        HB(SG_FIN_FLAG) = 1;
    ui_pend = 1;
    ui_pend_t0 = now_us();
    snprintf(ui_note, sizeof ui_note, "confirming");
    snprintf(res, len, "ok: confirming the finished screen");
#endif
}

static void sgui_tick(void)
{
#ifdef SG_FIN_FLAG
    if (!ui_pend || ui_ok != 1)
        return;
    if (HB(SG_FIN_FLAG) == 0) {        /* taken by the popup: it clicked its OK */
        ui_pend = 0;
        snprintf(ui_note, sizeof ui_note, "confirmed");
    } else if (now_us() - ui_pend_t0 > FIN_TIMEOUT_US) {
        if (!SG_READONLY)
            HB(SG_FIN_FLAG) = 0;       /* nobody took it: never leave it for a later popup */
        ui_pend = 0;
        snprintf(ui_note, sizeof ui_note, "not taken (no popup?)");
    }
#endif
}

static int sgui_json(char *buf, size_t len)
{
    if (!sgui_check())
        return snprintf(buf, len, ",\"ui\":null");
#ifdef SG_FIN_FLAG
#ifdef SG_LT_PWM
    if (sgui_lt_check())
        return snprintf(buf, len, ",\"ui\":{\"ok\":1,\"page\":%d,\"st\":%d,\"fin\":%d,\"pend\":%d,\"note\":\"%s\","
                        "\"light\":%d,\"sound\":%d}", HI(SG_PSTATE), HI(SG_RTM_ST), sgui_fin_possible(), ui_pend, ui_note,
                        HB(SG_UI + 0x13u) != 0, HB(SG_UI + 0x12u) != 0);
#endif
    return snprintf(buf, len, ",\"ui\":{\"ok\":1,\"page\":%d,\"st\":%d,\"fin\":%d,\"pend\":%d,\"note\":\"%s\"}",
                    HI(SG_PSTATE), HI(SG_RTM_ST), sgui_fin_possible(), ui_pend, ui_note);
#else
    return 0;
#endif
}
