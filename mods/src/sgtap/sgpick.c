/*
 * sgpick.c - resin profile picker on the touch screen. #included by sgtap.c after sgui.c. 16K Rev B V1.5.7B only (SG_PK_POP).
 *
 * Where: the file details popup of the file list (the one with the thumbnail and the Print button). The app's popups run through
 * one queue (SG_PK_POP = {queue, window, open u8, message}); a message is {u8, u16 window number, callback, item}; the details
 * popup is window 21 of widget2.bin with callback SG_PK_CB. Its panel (widget 1, 448 x 664) holds a "print mode" box (widget 10,
 * x 24 y 400, 247 x 46) and, for prints, an empty slot right of it (widget 14, x 271 y 386, hidden). Our button fills the free
 * right column (x 271 y 382, 153 x 96, above Delete / Copy at y 486): RESIN name / MOTION name. A tap opens the profile
 * manager (sgprof.c) over the whole panel: resin and motion profiles, use / edit / new; errors stay on it in red.
 * Not shown for the print history (source 3) and the resin calibration test (its own exposure sections).
 *
 * How (LVGL 8.3 inside the app, functions found by the app's own calls, see the private notes): everything runs in the UI thread,
 * from the usleep wrapper at the UI loop's sleep (sgsys.c, between two lv_timer_handler runs). Event callbacks only set
 * requests; the tick does the work, outside LVGL's event processing. Our objects are children of the popup's panel: LVGL deletes
 * them with the popup; the button's DELETE event clears our pointers (we never touch an object after that). Before anything is
 * added the popup's layout is compared with widget2.bin (sizes of widgets 1, 10, 14, 16; 14 hidden). Signatures pk_sig_target
 * (each called function's first words, the popup manager's code); kill switch /customer/mod/sgpick_disable.
 * live.json "pick": null (not available) or {"ok":1,"shown":N popups with the button,"seen":N popups looked at,"why":pk_fits of the
 * last one,"btn"/"panel":[x1,y1,x2,y2,flags] as LVGL has placed them,"err":"last error of the profile manager",
 * "set":{"page":UI page,"why":Settings tiles check (sgprof.c),"tiles":times added,"off":kill switch},"pm":0 closed / 1 open in
 * Settings / 2 open in the popup}.
 */
#ifdef SG_PK_POP
#include <dirent.h>

typedef void *lvo;
#define PK_MAX     24                  /* profiles listed */
#define PK_W1      (SG_PK_POP + 4u)    /* current window */
#define PK_OPEN    (SG_PK_POP + 8u)    /* u8: a popup is up */
#define PK_MSG     (SG_PK_POP + 12u)   /* its message */
#define EV_CLICKED 7
#define EV_DELETE  0x21
#define F_HIDDEN   0x1u
#define F_SCROLL   0x10u
/* style properties (LVGL 8.3 ids, as the app's own setters use them) */
#define S_BG       0x20u
#define S_BG_OPA   0x21u
#define S_BORDER_C 0x30u
#define S_BORDER_W 0x1032u
#define S_RADIUS   0x60u
#define S_SHADOW_W 0x840u
#define S_TEXT_C   0x457u
#define S_FONT     0x1459u
#define S_ALIGN    0x1009u
#define S_PAD_T    0x1810u
#define S_PAD_B    0x1811u
#define S_PAD_L    0x1812u
#define S_PAD_R    0x1813u
#define C_BOX      0xff131313u         /* the "print mode" box of the popup */
#define C_BOXLINE  0xff303030u
#define C_PANEL    0xff1a1a1au
#define C_SEL      0xff4a6a27u         /* the app's dark green (Print button border) */
#define C_SELLINE  0xff8ec72cu
#define C_WHITE    0xffffffffu
#define C_GREY     0xff9a9a9au
#define C_ERR      0xffff6a6au

#define lv_obj_create_(p)          ((lvo (*)(lvo))(uintptr_t)SG_LV_OBJ_CREATE)(p)
#define lv_btn_create_(p)          ((lvo (*)(lvo))(uintptr_t)SG_LV_BTN_CREATE)(p)
#define lv_label_create_(p)        ((lvo (*)(lvo))(uintptr_t)SG_LV_LABEL_CREATE)(p)
#define lv_obj_set_pos_(o, x, y)   ((void (*)(lvo, int, int))(uintptr_t)SG_LV_SET_POS)(o, x, y)
#define lv_obj_set_size_(o, w, h)  ((void (*)(lvo, int, int))(uintptr_t)SG_LV_SET_SIZE)(o, w, h)
#define lv_obj_add_event_cb_(o, cb, f, u) ((void *(*)(lvo, void (*)(void *), int, void *))(uintptr_t)SG_LV_ADD_EVENT)(o, cb, f, u)
#define lv_obj_add_flag_(o, f)     ((void (*)(lvo, uint32_t))(uintptr_t)SG_LV_ADD_FLAG)(o, f)
#define lv_obj_clear_flag_(o, f)   ((void (*)(lvo, uint32_t))(uintptr_t)SG_LV_CLEAR_FLAG)(o, f)
#define lv_label_set_text_(o, t)   ((void (*)(lvo, const char *))(uintptr_t)SG_LV_LABEL_TEXT)(o, t)
#define lv_obj_set_style_(o, p, v) ((void (*)(lvo, uint32_t, uint32_t, uint32_t))(uintptr_t)SG_LV_SET_STYLE)(o, p, v, 0)
#define lv_obj_del_(o)             ((void (*)(lvo))(uintptr_t)SG_LV_OBJ_DEL)(o)
#define app_font_(size)            ((uint32_t (*)(unsigned, unsigned))(uintptr_t)SG_PK_FONT)(size, 0)

static struct {
    int ok;                            /* 0 = not checked, 1 = ok, -1 = off */
    uintptr_t win, msg;                /* popup handled last (ours or skipped) */
    lvo btn, rl, ml;                   /* our button, its resin / motion name labels */
    volatile int req_open;             /* from the event callback */
    char shown[2][40];                 /* names shown */
    unsigned shown_n;                  /* popups that got the button */
    unsigned tick, seen;               /* UI loop calls with the popup up, popups looked at */
    int why;                           /* pk_fits result of the last popup */
    int bc[5], pc[5];                  /* button / panel: x1 y1 x2 y2 on the screen, flags */
} pk;

static int pk_check(void)
{
    if (!pk.ok) {
        pk.ok = in_chitu && access("/customer/mod/sgpick_disable", F_OK) != 0 ? 1 : -1;
        for (unsigned i = 0; pk.ok > 0 && i < sizeof pk_sig_target / sizeof pk_sig_target[0]; i++)
            if (HW(pk_sig_target[i].a) != pk_sig_target[i].w)
                pk.ok = -1;
    }
    return pk.ok > 0;
}

/* a widget of the app's window: {n, objs, header idx|type << 16, x|y << 16, w|h << 16, ...} */
static uintptr_t pk_wid(uintptr_t win, unsigned i)
{
    uintptr_t arr = HW(win + 8);
    return arr ? HW(arr + 4u * i) : 0;
}

static lvo pk_obj(uintptr_t wd)
{
    return wd && HW(wd + 4) ? (lvo)(uintptr_t)HW(HW(wd + 4)) : NULL;
}

static int pk_geom(uintptr_t wd, unsigned idx, int x, int y, int w, int h)
{
    return wd && (HW(wd + 8) & 0xffffu) == idx && HW(wd + 12) == ((uint32_t)(uint16_t)x | (uint32_t)(uint16_t)y << 16) &&
           HW(wd + 16) == ((uint32_t)(uint16_t)w | (uint32_t)(uint16_t)h << 16);
}

static void pk_box(lvo o, uint32_t bg, uint32_t line, int radius)
{
    lv_obj_set_style_(o, S_BG, bg);
    lv_obj_set_style_(o, S_BG_OPA, 255);
    lv_obj_set_style_(o, S_BORDER_C, line);
    lv_obj_set_style_(o, S_BORDER_W, line ? 1 : 0);
    lv_obj_set_style_(o, S_RADIUS, (uint32_t)radius);
    lv_obj_set_style_(o, S_SHADOW_W, 0);
    lv_obj_set_style_(o, S_PAD_T, 0);
    lv_obj_set_style_(o, S_PAD_B, 0);
    lv_obj_set_style_(o, S_PAD_L, 0);
    lv_obj_set_style_(o, S_PAD_R, 0);
}

static lvo pk_label(lvo parent, int size, uint32_t color, int center, const char *t)
{
    lvo l = lv_label_create_(parent);
    uint32_t f;
    if (!l)
        return NULL;
    lv_obj_set_style_(l, S_TEXT_C, color);
    if ((f = app_font_((unsigned)size)) != 0)          /* the sizes of this popup exist (widget2.bin styles) */
        lv_obj_set_style_(l, S_FONT, f);
    if (center)
        lv_obj_set_style_(l, S_ALIGN, 9);             /* LV_ALIGN_CENTER */
    lv_label_set_text_(l, t);
    return l;
}

static void pk_ev(void *e)
{
    int code = (int)(HW((uintptr_t)e + 8) & ~0x80u);
    int u = (int)HW((uintptr_t)e + 12);
    if (code == EV_DELETE && u == 1) {                 /* our button goes with the popup: forget everything */
        pk.btn = pk.rl = pk.ml = NULL;
        pk.req_open = 0;
        return;
    }
    if (code == EV_CLICKED && u == 1)
        pk.req_open = 1;
}

static void pk_cur(char *out, size_t len)
{
    pthread_mutex_lock(&elock);
    snprintf(out, len, "%s", rp.name);
    pthread_mutex_unlock(&elock);
}

/* where LVGL has put an object (lv_obj_t coords +0x14: int16 x1 y1 x2 y2) and its flags (+0x1c) */
static void pk_where(lvo o, int *c)
{
    for (int i = 0; i < 4; i++)
        c[i] = o ? (int)*(volatile int16_t *)((uintptr_t)o + 0x14u + 2u * (unsigned)i) : 0;
    c[4] = o ? (int)HW((uintptr_t)o + 0x1c) : 0;
}

#include "sgprof.c"

static void pk_btn_text(void)
{
    char t[2][40];
    pk_cur(t[0], sizeof t[0]);
    if (!t[0][0])
        snprintf(t[0], sizeof t[0], "none");
    pm_mname(t[1], sizeof t[1]);
    for (int k = 0; k < 2; k++) {
        lvo l = k ? pk.ml : pk.rl;
        if (strlen(t[k]) > 13)
            memcpy(t[k] + 11, "..", 3);
        if (l && strcmp(t[k], pk.shown[k]) != 0) {
            snprintf(pk.shown[k], sizeof pk.shown[k], "%s", t[k]);
            lv_label_set_text_(l, t[k]);
        }
    }
}

/* the popup is the file details popup for a print, laid out as widget2.bin says, and the slot is free: 0 = yes, else why not
 * (live.json pick.why): 1 another popup, 2 calibration test / print history, 3 window header, 4 widget 14, 5 panel / box / Print,
 * 6 widget 14 shown */
static int pk_fits(uintptr_t win, uintptr_t msg)
{
    uintptr_t w14;
    lvo o14;
    if ((HW(msg) >> 16 & 0xffffu) != 21u || HW(msg + 4) != SG_PK_CB)
        return 1;
    if (HW(msg + 8) == SG_PK_CAL || HW(SG_PK_SRC) >= 3u)
        return 2;
    if ((HW(win + 4) >> 16) != (17u | 21u << 8))      /* {offset, u16, count 17, window 21} as read from widget2.bin */
        return 3;
    w14 = pk_wid(win, 14);
    if (!pk_geom(w14, 14, 271, 386, 148, 56) || !(o14 = pk_obj(w14)))
        return 4;
    if (!pk_geom(pk_wid(win, 1), 1, 16, 12, 448, 664) || !pk_geom(pk_wid(win, 10), 10, 24, 400, 247, 46) ||
        !pk_geom(pk_wid(win, 16), 16, 24, 582, 400, 62))
        return 5;
    return HW((uintptr_t)o14 + 0x1c) & F_HIDDEN ? 0 : 6;   /* lv_obj_t flags: widget 14 hidden (prints) */
}

/* UI thread, from the UI loop's sleep */
static void sgpick_tick(void)
{
    uintptr_t win, msg;
    lvo panel;
    if (!pk_check())
        return;
    pm_tick();                                         /* the profile manager + the Settings tiles */
    if (!HB(PK_OPEN) || !(win = HW(PK_W1)) || !(msg = HW(PK_MSG)))
        return;
    if (win == pk.win && msg == pk.msg) {
        if (!pk.btn)
            return;
        if (pk.req_open) {
            pk.req_open = 0;
            if ((panel = pk_obj(pk_wid(win, 1))))
                pm_open(panel, 0, 0, 448, 664, 0, 2, NULL);
        }
        if (!(++pk.tick & 63)) {                       /* the dashboard may change them too */
            pk_btn_text();
            pk_where(pk.btn, pk.bc);                   /* for live.json: where the button really is */
            pk_where(pk_obj(pk_wid(win, 1)), pk.pc);
        }
        return;
    }
    pk.win = win;                                      /* a new popup: ours or not, look at it once */
    pk.msg = msg;
    pk.btn = pk.rl = pk.ml = NULL;
    pk.req_open = 0;
    pk.shown[0][0] = pk.shown[1][0] = 0;
    pk.seen++;
    if (pm.cfg & CF_NOPICK) {                         /* switched off in CFW settings */
        pk.why = 7;
        return;
    }
    if ((pk.why = pk_fits(win, msg)) != 0 || !(panel = pk_obj(pk_wid(win, 1))))
        return;
    if (!(pk.btn = lv_btn_create_(panel)))
        return;
    lv_obj_set_pos_(pk.btn, 271, 382);
    lv_obj_set_size_(pk.btn, 153, 96);
    pk_box(pk.btn, C_BOX, C_SELLINE, 10);
    lv_obj_set_style_(pk.btn, S_BORDER_W, 2);
    lv_obj_add_event_cb_(pk.btn, pk_ev, EV_CLICKED, (void *)(uintptr_t)1);
    lv_obj_add_event_cb_(pk.btn, pk_ev, EV_DELETE, (void *)(uintptr_t)1);
    pm_text(pk.btn, 12, 6, 0x12, C_GREY, "RESIN");
    pk.rl = pm_text(pk.btn, 12, 24, 0x16, C_WHITE, "");
    pm_text(pk.btn, 12, 50, 0x12, C_GREY, "MOTION");
    pk.ml = pm_text(pk.btn, 12, 68, 0x16, C_WHITE, "");
    pk_btn_text();
    pk.shown_n++;
}

static int sgpick_json(char *buf, size_t len)
{
    char e[100];
    size_t j = 0;
    if (pk.ok < 0 || (!pk.ok && !pk_check()))
        return snprintf(buf, len, ",\"pick\":null");
    for (size_t i = 0; pm.err[i] && j < sizeof e - 2; i++)
        if (pm.err[i] != '"' && pm.err[i] != '\\' && (unsigned char)pm.err[i] >= 32)
            e[j++] = pm.err[i];
    e[j] = 0;
    return snprintf(buf, len, ",\"pick\":{\"ok\":1,\"shown\":%u,\"seen\":%u,\"why\":%d,\"btn\":[%d,%d,%d,%d,%d],"
                    "\"panel\":[%d,%d,%d,%d,%d],\"err\":\"%s\",\"set\":{\"page\":%u,\"why\":%d,\"tiles\":%u,\"off\":%d,"
                    "\"slot\":%d,\"blk\":[%d,%d,%d,%d]},\"pm\":%d,\"cfg\":%d,\"mode\":%d,\"back\":%d}", pk.shown_n, pk.seen, pk.why,
                    pk.bc[0], pk.bc[1], pk.bc[2], pk.bc[3], pk.bc[4], pk.pc[0], pk.pc[1], pk.pc[2], pk.pc[3], pk.pc[4], e,
                    HW(PM_PAGE), pm.why, pm.tiles_n, pm.off < 0, pm.cslot, pm.blk[0], pm.blk[1], pm.blk[2], pm.blk[3],
                    pm.root ? pm.ctx : 0, pm.cfg, pm.mbox ? pm.mshown : -2, pm.bcatch != NULL);
}
#else
static void sgpick_tick(void) {}
static int sgpick_json(char *buf, size_t len) { return snprintf(buf, len, ",\"pick\":null"); }
#endif
