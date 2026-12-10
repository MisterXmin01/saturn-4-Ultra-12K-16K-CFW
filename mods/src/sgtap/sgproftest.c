/*
 * sgproftest.c - host test of the touch screen profile manager (sgprof.c) with stand-in LVGL objects:
 *   gcc -Wall -Wextra -o /tmp/sgproftest mods/src/sgtap/sgproftest.c && /tmp/sgproftest
 * Taps buttons by their text, checks the files written (resin + tilt profile formats as the dashboard writes them), the
 * commands sent ("resin NAME", "tilt N A..Y", "tiltmode 1/0") and that the overlay's objects are all gone after Close.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef void *lvo;
#define HW(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define real_open open
#define real_close close
static uint32_t fake_page = 4;          /* UI page: neither Settings nor the print page */
#define SG_PSTATE ((uintptr_t)&fake_page)
#define S_BORDER_W 0x1032u
#define S_PAD_T 0x1810u
#define S_PAD_L 0x1812u
#define S_PAD_R 0x1813u
#define S_BG 0x20u
#define HB(a) (*(volatile uint8_t *)(uintptr_t)(a))
static uint32_t fake_zero[16];          /* window 0 / menu words: nothing there */
static uint8_t fake_pmode;
static char cfgdir[160];
#define PM_WIN0 ((uintptr_t)&fake_zero[0])
#define PM_MENU ((uintptr_t)&fake_zero[1])
#define PM_MPAGE ((uintptr_t)&fake_zero[2])
#define PM_MLAST ((uintptr_t)&fake_zero[3])
#define PM_PRESS ((uintptr_t)&fake_zero[4])
#define PM_RELEASE ((uintptr_t)&fake_zero[5])
#define PM_PMODE ((uintptr_t)&fake_pmode)
#define PM_TRTEXT 0u
#define PM_SAVEUI 0u
#define PM_CFGDIR cfgdir
#define PM_TILT_OK() 1
#define PM_HTAB ((uintptr_t)&fake_zero[6])
#define PM_H34 0x45aecu
#define RP_ROWS 16
#define RP_LAYMAX 200
#define T_NMAX 999
#define EV_CLICKED 7
#define EV_DELETE 0x21
#define F_HIDDEN 0x1u
#define F_SCROLL 0x10u
#define S_BG_OPA 0x21u
#define C_BOX 1u
#define C_BOXLINE 2u
#define C_PANEL 3u
#define C_SEL 4u
#define C_SELLINE 5u
#define C_WHITE 6u
#define C_GREY 7u
#define C_ERR 8u

static char sg_csvdir[128];
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---- stand-in LVGL ---- */
struct obj { struct obj *parent; int alive, click, del, longrep, x, y, w, h; char text[128]; uint32_t flags; };
#define NOBJ 4000
static struct obj objs[NOBJ];
static int nobj;
static void (*del_cb)(void *);
static lvo mk(lvo p)
{
    struct obj *o = &objs[nobj++];
    if (nobj >= NOBJ) { printf("too many objects\n"); exit(1); }
    memset(o, 0, sizeof *o);
    o->parent = p;
    o->alive = 1;
    o->click = -1;
    return o;
}
static void ev_send(struct obj *o, int code, int u, void (*cb)(void *))
{
    uint32_t e[4] = {0, 0, (uint32_t)code, (uint32_t)u};
    (void)o;
    cb(e);
}
static void obj_del(lvo x)
{
    struct obj *o = x;
    if (!o->alive) { printf("double delete\n"); fails++; return; }
    for (int i = 0; i < nobj; i++)
        if (objs[i].alive && objs[i].parent == o)
            obj_del(&objs[i]);
    o->alive = 0;
    if (o->del && del_cb)
        ev_send(o, EV_DELETE, o->del, del_cb);
}
static void add_cb(lvo x, void (*cb)(void *), int f, void *u)
{
    struct obj *o = x;
    if (f == EV_CLICKED) o->click = (int)(uintptr_t)u;
    else if (f == EV_DELETE) { o->del = (int)(uintptr_t)u; del_cb = cb; }
    else o->longrep = 1;
}
#define lv_obj_create_(p) mk(p)
#define lv_btn_create_(p) mk(p)
#define lv_obj_set_pos_(o, X, Y) (((struct obj *)(o))->x = (X), ((struct obj *)(o))->y = (Y))
#define lv_obj_set_size_(o, W, H) (((struct obj *)(o))->w = (W), ((struct obj *)(o))->h = (H))
#define lv_obj_add_event_cb_(o, cb, f, u) add_cb(o, cb, f, u)
#define lv_obj_add_flag_(o, f) (((struct obj *)(o))->flags |= (f))
#define lv_obj_clear_flag_(o, f) (((struct obj *)(o))->flags &= ~(uint32_t)(f))
#define lv_label_set_text_(o, t) snprintf(((struct obj *)(o))->text, 128, "%s", t)
#define lv_obj_set_style_(o, p, v) ((void)(o), (void)(p), (void)(v))
#define lv_obj_del_(o) obj_del(o)
#define lv_img_create_(p) mk(p)
#define lv_img_set_src_(o, s) ((void)(o), (void)(s))
static void pk_box(lvo o, uint32_t bg, uint32_t line, int r) { (void)o; (void)bg; (void)line; (void)r; }
static lvo pk_label(lvo p, int size, uint32_t c, int center, const char *t)
{
    lvo l = mk(p);
    (void)size; (void)c; (void)center;
    lv_label_set_text_(l, t);
    return l;
}
static lvo pk_obj(uintptr_t wd) { (void)wd; return NULL; }
static int pk_geom(uintptr_t wd, unsigned i, int x, int y, int w, int h) { (void)wd; (void)i; (void)x; (void)y; (void)w; (void)h; return 0; }
static void pk_where(lvo o, int *c) { (void)o; memset(c, 0, 5 * sizeof *c); }

/* ---- stand-in app state ---- */
static char cur_resin[40], last_cmd[200];
static pthread_mutex_t t_lock = PTHREAD_MUTEX_INITIALIZER;
static double tc_v[13];
static int tc_have, tc_on;
static const double tp_stock[13] = {50, 36, 36, 36, 36, 0, 0, 72, 72, 72, 72, 0, 0};
static int rp_name_ok(const char *n)
{
    size_t l = strlen(n);
    if (l < 1 || l > 32 || n[0] == '.')
        return 0;
    for (size_t i = 0; i < l; i++)
        if (!((n[i] >= 'A' && n[i] <= 'Z') || (n[i] >= 'a' && n[i] <= 'z') || (n[i] >= '0' && n[i] <= '9') ||
              n[i] == '_' || n[i] == '.' || n[i] == '-' || n[i] == ' '))
            return 0;
    return 1;
}
static int tp_valid(const double v[13])
{
    static const char ang[13] = {0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 1, 1};
    if (v[0] != (int)v[0] || v[0] < 0 || v[0] > T_NMAX)
        return 0;
    for (int i = 1; i < 13; i++) {
        int x = (int)v[i];
        if (v[i] != x || (x & 1))
            return 0;
        if (ang[i] ? x != 0 && (x < 10 || x > 120) : x < 10 || x > 144)
            return 0;
    }
    return 1;
}
static int sgtilt_read(double v[13]) { (void)v; return 0; }
static void sgexpo_resin_cmd(const char *c, char *res, size_t len)
{
    snprintf(last_cmd, sizeof last_cmd, "resin %s", c);
    snprintf(cur_resin, sizeof cur_resin, "%s", strcmp(c, "off") ? c : "");
    snprintf(res, len, "ok");
}
static void sgtilt_cmd(const char *c, char *res, size_t len)
{
    double v[13];
    char *e;
    snprintf(last_cmd, sizeof last_cmd, "tilt %s", c);
    for (int i = 0; i < 13; i++) { v[i] = strtod(c, &e); c = e; }
    if (!tp_valid(v)) { snprintf(res, len, "error: tilt values out of range"); return; }
    memcpy(tc_v, v, sizeof v);
    tc_have = 1;
}
static void sgtilt_mode_cmd(const char *c, char *res, size_t len)
{
    tc_on = c[0] == '1';
    snprintf(last_cmd, sizeof last_cmd, "tiltmode %c", c[0]);
    (void)res; (void)len;
}
static void pk_cur(char *out, size_t len) { snprintf(out, len, "%s", cur_resin); }

#include "sgprof.c"

/* ---- helpers ---- */
static struct obj *find(const char *t)                /* a live clickable button whose label is t */
{
    for (int i = 0; i < nobj; i++)
        if (objs[i].alive && objs[i].parent && objs[i].parent->alive && objs[i].parent->click > 0 && strcmp(objs[i].text, t) == 0)
            return objs[i].parent;
    return NULL;
}
static int tap(const char *t)
{
    struct obj *b = find(t);
    if (!b) { printf("FAIL: no button \"%s\"\n", t); fails++; return 0; }
    ev_send(b, EV_CLICKED, b->click, pm_ev);
    pm_tick();
    return 1;
}
static void slurp(const char *rel, char *buf, size_t len)
{
    char p[300];
    FILE *f;
    size_t r = 0;
    snprintf(p, sizeof p, "%s/%s", sg_csvdir, rel);
    if ((f = fopen(p, "r"))) { r = fread(buf, 1, len - 1, f); fclose(f); }
    buf[r] = 0;
}
static int live(void) { int n = 0; for (int i = 0; i < nobj; i++) n += objs[i].alive; return n; }
static const char *vtext(int f) { return pm.vlab[f] ? ((struct obj *)pm.vlab[f])->text : "?"; }

int main(void)
{
    char buf[2000], p[300];
    lvo panel;
    snprintf(sg_csvdir, sizeof sg_csvdir, "/tmp/sgproftest.%d", (int)getpid());
    mkdir(sg_csvdir, 0755);
    snprintf(p, sizeof p, "%s/resins", sg_csvdir);
    mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/resins/Grey.txt", sg_csvdir);
    FILE *f;
    f = fopen(p, "w");
    fputs("bottom 6\ntransition 4\npreheat 32\n20 25000 1500 0 0\n50 30000 2500 5000 3000\n", f);
    fclose(f);
    pm.off = -1;                                       /* no Settings page here */
    snprintf(cfgdir, sizeof cfgdir, "%s", sg_csvdir);
    snprintf(p, sizeof p, "%s/VERSION", cfgdir);
    f = fopen(p, "w");
    fputs("saturn4-fw mod V9.87 (test)\n", f);
    fclose(f);
    panel = mk(NULL);
    int base = live();

    /* resin list: Grey + none; use Grey */
    pm_open(panel, 0, 0, 448, 664, 0, 2, NULL);
    CHECK(find("Grey") && find("No profile (file settings)") && find("+ New"), "resin list");
    tap("Grey");
    CHECK(strcmp(last_cmd, "resin Grey") == 0, "use Grey: %s", last_cmd);
    /* edit: printtemp card -> 20 -> 22, bottom time 0.050 +0.5 s, save (in use: reloaded) */
    {
        struct obj *e = NULL;
        for (int i = 0; i < nobj; i++)
            if (objs[i].alive && strcmp(objs[i].text, "Edit") == 0) e = objs[i].parent;
        CHECK(e != NULL, "edit button");
        if (e) { ev_send(e, EV_CLICKED, e->click, pm_ev); pm_tick(); }
    }
    CHECK(pm.view == 1 && pm.nf == 8, "editor fields %d", pm.nf);
    CHECK(strcmp(vtext(0), "32 °C") == 0 && strcmp(vtext(1), "card") == 0 && strcmp(vtext(6), "30.0 s") == 0, "values %s %s %s",
          vtext(0), vtext(1), vtext(6));
    {   /* + of field 1 three times, + of field 6 once */
        lvo plus1 = NULL, plus6 = NULL;
        for (int i = 0; i < nobj; i++)
            if (objs[i].alive && objs[i].click == PM_STEP + 3) plus1 = &objs[i];
            else if (objs[i].alive && objs[i].click == PM_STEP + 13) plus6 = &objs[i];
        CHECK(plus1 && plus6 && ((struct obj *)plus1)->longrep, "steppers");
        for (int k = 0; k < 3; k++) { ev_send(plus1, EV_CLICKED, PM_STEP + 3, pm_ev); pm_tick(); }
        ev_send(plus6, EV_LONGREP, PM_STEP + 13, pm_ev);
        pm_tick();
    }
    CHECK(strcmp(vtext(1), "22 °C") == 0 && strcmp(vtext(6), "30.5 s") == 0, "stepped %s %s", vtext(1), vtext(6));
    last_cmd[0] = 0;
    tap("Save");
    slurp("resins/Grey.txt", buf, sizeof buf);
    CHECK(strcmp(buf, "bottom 6\ntransition 4\npreheat 32\nprinttemp 22\n20 25000 1500 0 0\n50 30500 2500 5000 3000\n") == 0,
          "resin file:\n%s", buf);
    CHECK(strcmp(last_cmd, "resin Grey") == 0, "reload after save: %s", last_cmd);
    /* duplicate -> "Grey 2", delete it (two taps) */
    tap("Duplicate");
    CHECK(strcmp(pm.ename, "Grey 2") == 0 && pm_exists(0, "Grey 2"), "duplicate %s", pm.ename);
    tap("Delete");
    tap("Sure?");
    CHECK(!pm_exists(0, "Grey 2") && pm.view == 0, "delete");
    /* new resin */
    tap("+ New");
    CHECK(strcmp(pm.ename, "Resin") == 0 && pm_exists(0, "Resin"), "new resin %s", pm.ename);
    /* layer heights: add one (50 there -> 30, times of the nearest), step it to 35, save (thinnest first), remove 50 */
    tap("+ Add layer height");
    CHECK(pm.nrow == 2 && pm.um[1] == 30 && pm.f[6].v == 30000 && pm.f[7].v == 2500 && pm.nf == 8, "added %d %d", pm.nrow, pm.um[1]);
    {
        lvo up = NULL;
        for (int i = 0; i < nobj; i++)
            if (objs[i].alive && objs[i].click == PM_UM + 3) up = &objs[i];
        CHECK(up != NULL, "height +");
        if (up) { ev_send(up, EV_CLICKED, PM_UM + 3, pm_ev); pm_tick(); }
        CHECK(pm.um[1] == 35 && pm.ghead[1] && strcmp(((struct obj *)pm.ghead[1])->text, "0.035 MM LAYERS") == 0, "height %d", pm.um[1]);
    }
    tap("Save");
    slurp("resins/Resin.txt", buf, sizeof buf);
    CHECK(strcmp(buf, "35 30000 2500 0 0\n50 30000 2500 0 0\n") == 0, "two heights:\n%s", buf);
    {
        lvo rm = NULL;
        for (int i = 0; i < nobj; i++)
            if (objs[i].alive && objs[i].click == PM_RDEL + 0) rm = &objs[i];
        CHECK(rm != NULL, "remove button");
        if (rm) { ev_send(rm, EV_CLICKED, PM_RDEL, pm_ev); pm_tick(); }
        CHECK(pm.nrow == 2 && find("Sure?"), "remove armed");
        tap("Sure?");
        CHECK(pm.nrow == 1 && pm.um[0] == 35 && !find("Remove"), "removed: %d rows, %d", pm.nrow, pm.um[0]);
    }
    tap("Save");
    slurp("resins/Resin.txt", buf, sizeof buf);
    CHECK(strcmp(buf, "35 30000 2500 0 0\n") == 0, "one height:\n%s", buf);
    tap("Back");

    /* motion tab: new from stock, step the slow release angle 0 -> 10 -> 20, speed after +4, use it */
    tap("Motion profiles");
    CHECK(find("Stock speeds (custom off)") != NULL, "motion list");
    tap("+ New");
    CHECK(pm.view == 1 && pm.nf == 13 && strcmp(vtext(3), "same") == 0, "motion editor %d %s", pm.nf, vtext(3));
    {
        lvo a = NULL, s = NULL;
        for (int i = 0; i < nobj; i++)
            if (objs[i].alive && objs[i].click == PM_STEP + 5) a = &objs[i];        /* field 2 + */
            else if (objs[i].alive && objs[i].click == PM_STEP + 7) s = &objs[i];   /* field 3 + */
        ev_send(s, EV_CLICKED, PM_STEP + 7, pm_ev); pm_tick();                       /* "same": no change */
        CHECK(!pm.dirty, "same speed stays");
        for (int k = 0; k < 2; k++) { ev_send(a, EV_CLICKED, PM_STEP + 5, pm_ev); pm_tick(); }
        for (int k = 0; k < 2; k++) { ev_send(s, EV_CLICKED, PM_STEP + 7, pm_ev); pm_tick(); }
    }
    CHECK(strcmp(vtext(2), "12°") == 0 && strcmp(vtext(3), "40 °/s") == 0, "angle %s after %s", vtext(2), vtext(3));
    {   /* slow release graph: 0-12 deg at 36 deg/s, then 40 deg/s; slow return one bar (angle off) */
        struct obj *b0 = pm.gbar[0][0], *b1 = pm.gbar[0][1], *r1 = pm.gbar[1][1];
        CHECK(b0 && b1 && b0->w == 12 * PM_GW / 140 && b1->x == b0->w && b1->w == PM_GW - b0->w && !(b1->flags & F_HIDDEN) &&
              b1->h > b0->h && r1 && (r1->flags & F_HIDDEN), "graph %d %d %d %d", b0 ? b0->w : -1, b1 ? b1->x : -1, b1 ? b1->w : -1,
              b1 ? (int)b1->flags : -1);
        lvo n = NULL;
        for (int i = 0; i < nobj; i++)
            if (objs[i].alive && objs[i].click == PM_STEP + 1) n = &objs[i];
        CHECK(strcmp(((struct obj *)pm.banner[1])->text, "FAST STAGE  ·  from layer 51") == 0, "banner %s", ((struct obj *)pm.banner[1])->text);
        ev_send(n, EV_CLICKED, PM_STEP + 1, pm_ev); pm_tick();
        CHECK(strcmp(((struct obj *)pm.banner[0])->text, "SLOW STAGE  ·  layers 1 - 51") == 0 &&
              strcmp(((struct obj *)pm.banner[1])->text, "FAST STAGE  ·  from layer 52") == 0, "banners %s / %s",
              ((struct obj *)pm.banner[0])->text, ((struct obj *)pm.banner[1])->text);
        lvo m = NULL;
        for (int i = 0; i < nobj; i++)
            if (objs[i].alive && objs[i].click == PM_STEP + 0) m = &objs[i];
        ev_send(m, EV_CLICKED, PM_STEP + 0, pm_ev); pm_tick();
    }
    tap("Use this");
    slurp("tiltprofiles/Motion.txt", buf, sizeof buf);
    CHECK(strstr(buf, "n 50\nslow release 36 12 40\nslow return 36 0 36\nfast release 72 0 72\nfast return 72 0 72\n") != NULL,
          "tilt file:\n%s", buf);
    CHECK(tc_on && tc_v[3] == 36 && tc_v[6] == 12 && tc_v[4] == 40, "tilt applied: %s", last_cmd);
    CHECK(pm.eact, "in use");
    tap("Back");
    CHECK(pm.sel[0] == 1, "motion marked in use");
    {
        char nm[40];
        pm_mname(nm, sizeof nm);
        CHECK(strcmp(nm, "Motion") == 0, "motion name %s", nm);
    }
    tap("Stock speeds (custom off)");
    CHECK(!tc_on, "stock");
    tap("Close");
    CHECK(pm.root == NULL && live() == base, "objects left %d (base %d)", live(), base);

    /* the header's back arrow: editor -> list -> closed */
    pm_open(panel, 0, 0, 448, 664, 1, 2, NULL);
    tap("+ New");
    CHECK(pm.view == 1, "editor for back");
    ev_send(NULL, EV_CLICKED, PM_HBACK, pm_ev); pm_tick();
    CHECK(pm.root && pm.view == 0, "back to the list");
    ev_send(NULL, EV_CLICKED, PM_HBACK, pm_ev); pm_tick();
    CHECK(pm.root == NULL && live() == base, "back closes, objects left %d", live());

    /* CFW settings: version, switches as files */
    pm_open(panel, 0, 0, 480, 700, 2, 1, NULL);
    CHECK(find("Close") && pm.tab == 2, "cfw settings");
    {
        int ok = 0;
        for (int i = 0; i < nobj; i++)
            if (objs[i].alive && strcmp(objs[i].text, "saturn4-fw mod V9.87") == 0) ok = 1;
        CHECK(ok, "version line");
        struct obj *b = NULL;
        for (int i = 0; i < nobj; i++)
            if (objs[i].alive && objs[i].click == PM_CFG + 0) b = &objs[i];
        CHECK(b && strcmp(objs[b - objs + 1].text, "On") == 0, "plain background on by default");
        ev_send(b, EV_CLICKED, PM_CFG + 0, pm_ev); pm_tick();
        snprintf(p, sizeof p, "%s/stockbg", cfgdir);
        CHECK(access(p, F_OK) == 0 && (pm.cfg & CF_STOCKBG), "stockbg written");
        ev_send(b, EV_CLICKED, PM_CFG + 0, pm_ev); pm_tick();
        CHECK(access(p, F_OK) != 0 && !(pm.cfg & CF_STOCKBG), "stockbg removed");
        ev_send(b, EV_CLICKED, PM_CFG + 2, pm_ev); pm_tick();
        snprintf(p, sizeof p, "%s/pickbtn_off", cfgdir);
        CHECK(access(p, F_OK) == 0 && (pm.cfg & CF_NOPICK), "pickbtn_off written");
    }
    tap("Close");
    CHECK(pm.root == NULL && live() == base, "cfw closed, objects left %d", live());
    CHECK(pm_mode_next(0, 1) == 1 && pm_mode_next(1, 1) == 2 && pm_mode_next(2, 1) == 0 && pm_mode_next(0, -1) == 2 &&
          pm_mode_next(2, -1) == 1 && pm_mode_next(1, -1) == 0, "print mode order");
    tc_on = 1;
    CHECK(pm_mode_cur() == 2, "custom when custom speeds are on");
    tc_on = 0;
    fake_pmode = 1;
    CHECK(pm_mode_cur() == 1, "high speed");

    /* from a Settings tile: a title instead of the tabs */
    pm_open(panel, 0, 0, 480, 700, 1, 1, NULL);
    CHECK(!find("Resin profiles") && !find("Motion profiles") && find("+ New"), "no tabs from the tile");
    tap("Close");
    /* the Print mode page was left: our button there goes */
    {
        int before = live();
        pm.mpbtn = mk(panel);
        pm.mplab = mk(pm.mpbtn);
        pm.mgone = 1;
        pm_tick();
        CHECK(pm.mpbtn == NULL && live() == before, "mode button removed, objects %d / %d", live(), before);
    }

    /* the Print mode page's entry in the app's handler table: swapped only when it is the app's own */
    {
        static uint32_t tbl[40];
        fake_zero[6] = (uint32_t)(uintptr_t)tbl;
        if ((uintptr_t)tbl == fake_zero[6]) {             /* 32-bit addresses only (the test may run 64-bit) */
            tbl[34] = 0x12345u;
            pm_h34_install();
            CHECK(pm.h34 == -1 && tbl[34] == 0x12345u, "foreign entry kept");
        }
        fake_zero[6] = 0;
    }

    /* the overlay goes with its parent (popup closed) */
    pm_open(panel, 0, 0, 448, 664, 1, 2, NULL);
    obj_del(panel);
    CHECK(pm.root == NULL && pm.body == NULL, "forgotten with the panel");
    pm_tick();

    snprintf(buf, sizeof buf, "rm -rf %s", sg_csvdir);
    if (system(buf) != 0) {}
    printf(fails ? "%d FAILED\n" : "sgproftest: all passed\n", fails);
    return fails != 0;
}
