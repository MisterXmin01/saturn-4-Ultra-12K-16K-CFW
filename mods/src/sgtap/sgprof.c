/*
 * sgprof.c - resin and motion (tilt speed) profiles on the touch screen: list, use, edit, duplicate, delete, new.
 * #included by sgpick.c (uses its LVGL helpers); 16K Rev B V1.5.7B only (SG_PK_POP).
 *
 * Three ways in:
 *  - Settings: UI page 3 shows its menus as containers of widget2.bin window 3; container widget 3 (0,100 480 x 700) is
 *    Settings: tile pages side by side, 464 px apart (page 2: Print mode 480,25, Version upgrade 714,25, Service 480,345).
 *    The app pages them itself (LVGL scrolling off): menu 0x2ea2b8 (3 = Settings), page 0x2ea2bc, last page 0x2ea2c0
 *    (Settings: 1); a swipe over 20 px moves the page, the page tick scrolls to (480 - 16) * page, the dots are drawn from
 *    page / last page. We add a third page: an object at x 928 (480 x 700, so the container can scroll to 928) with two
 *    tiles like the app's (16,25 / 250,25, 214 x 300, the app's icons 2159 / 2596), "Resin profiles" and "Motion profiles"
 *    with the profile in use, and set the last page to 2 while Settings is shown. A third tile, "CFW settings", fills the
 *    free slot of page 2 (714,345; only the app's empty object 710,125 234 x 234 reaches into it), else page 3 (16,345).
 *    While one of our menus is open over Settings the last page is 0 (the app draws no dots then) and the page stays. Our objects pass their touches on to the
 *    container (EVENT_BUBBLE), so the app's swipe works on them too; a tap counts only when the app's own press / release
 *    points (0x2ea30c / 0x2ea310) are at most 20 px apart, as for its tiles. Added only while Settings is on the screen,
 *    when widgets 3 / 20 / 33 / 44 are where widget2.bin puts them and nothing shown covers the new tiles (pick.set why).
 *  - the file details popup: its RESIN / MOTION button (sgpick.c).
 *  - the print page (UI page 10, window 10): a "Profiles" button on the preview's top right; live adjustments (a saved
 *    resin profile in use is reloaded: its times apply from the next layer; a motion profile in use is re-sent).
 *  - the Print mode page (UI page 34, window 34: box 0, mode name 1, arrows 2 / 3; the app flips its byte SG_UI + 0x75c
 *    0 low / 1 high speed on either arrow and saves it): a third state "Custom" = custom tilt speeds on (tiltmode 1, the
 *    motion profile in use); Low / High speed switch them off (stock speeds of that mode). Our callbacks on the arrows run
 *    after the app's; pm_tick then sets the byte (+ save_ui_params) and the tilt mode for the state after the one shown,
 *    and shows "Custom" with the app's icon 2596 and a "Resin & motion profiles" button under the box.
 * The header's back arrow (window 0 widget 9, it sends the page the app's "back" event: Settings -> home) is covered by a
 * clear button of ours while a menu of ours is open: it goes back one step in our menu (editor -> list -> closed).
 * CFW settings (tab 2): version, dashboard address, switches kept as files in /customer/mod: stockbg (the stock dotted
 * wallpaper, window 0 widgets 0 / 4 = image 2041; default: their image hidden, black), prbtn_off, pickbtn_off, pmode_off.
 * One overlay at a time (pm.root): a child of the Settings container, of the popup's panel, of the print page's background
 * (widget 0) or of the Print mode page, so LVGL deletes it with them; its DELETE event clears our pointers. Event callbacks only queue codes; pm_tick
 * (UI thread, from sgpick_tick, outside LVGL's event processing) does the work.
 * Files as the dashboard writes them: <csvdir>/resins/<name>.txt (bottom / transition / preheat / printtemp lines, then rows
 * "um bottom_ms normal_ms wait_b_ms wait_n_ms") and <csvdir>/tiltprofiles/<name>.txt ("n N" + four "stage move first angle
 * then" lines). Use = "resin NAME" (sgexpo_resin_cmd) / "tilt N A..Y" + "tiltmode 1"; the motion profile in use is the one
 * whose values equal the printer's custom tilt values (custom speeds on). Kill switch for the Settings tiles:
 * /customer/mod/sgprof_disable (sgpick_disable switches all of it off).
 */
#include <netinet/in.h>
#include <sys/socket.h>
#include <net/if.h>
#include <sys/ioctl.h>

#define PM_MAX     24                  /* profiles listed per kind */
#define PM_RROWS   RP_ROWS             /* resin rows edited */
#define PM_FMAX    (4 + 2 * PM_RROWS)
#define PM_PAGE    SG_PSTATE           /* ui_page_cur */
#define PM_WIDGETS 0x302c24u           /* ui_widgets_page: the current page's widget structs by widget index */
#define PM_SETPAGE 3u
#define EV_LONGREP 6                   /* LV_EVENT_LONG_PRESSED_REPEAT */
#define PM_PRPAGE  10u                 /* the print page */
#ifndef PM_WIN0
#define PM_MENU    0x2ea2b8u           /* menus of page 3: shown menu (3 = Settings), its page, its last page */
#define PM_MPAGE   0x2ea2bcu
#define PM_MLAST   0x2ea2c0u
#define PM_PRESS   0x2ea30cu           /* lv_point_t of the last press / click on page 3 (the app's tap test) */
#define PM_RELEASE 0x2ea310u
#define PM_WIN0    0x302c20u           /* window 0 (background, header with the back arrow): widget structs by index */
#define PM_PMODE   (SG_UI + 0x75cu)    /* print mode byte: 0 low speed, 1 high speed */
#define PM_TRTEXT  0xbd680u            /* const char *tr_text(int id) */
#define PM_SAVEUI  SG_SAVE_UI          /* int save_ui_params(void) */
#define PM_CFGDIR  "/customer/mod"
#define PM_TILT_OK() (tp_ok && h_ok && w_ok)
#define PM_HTAB    0x302c28u           /* -> the app's page handler table (heap), one entry per UI page */
#define PM_H34     0x45aecu            /* its entry for the Print mode page */
#endif
#define PM_MODEPAGE 34u
#define CF_STOCKBG 1                   /* CFW settings: switch files in PM_CFGDIR */
#define CF_NOPRBTN 2
#define CF_NOPICK  4
#define CF_NOMODE  8
#define PM_NCFG    4
#define F_BUBBLE   0x4000u             /* LV_OBJ_FLAG_EVENT_BUBBLE */
#define F_CLICK    0x2u                /* LV_OBJ_FLAG_CLICKABLE */
#define C_TILE     0xff2e2e2eu         /* the app's tiles (measured on the screen): #2e2e2e at opa 94 (see-through), 1 px #373737 */
#define C_TILEOPA  94
#define C_TILELINE 0xff373737u
#define C_SLOW     0xff4f8fd6u         /* stage colours: slow blue, fast orange */
#define C_SLOWBG   0xff142536u
#define C_FAST     0xffe0903au
#define C_FASTBG   0xff36250fu
#define PM_GW      150                 /* speed graph inside */
#define PM_GH      46
#ifndef lv_img_create_
#define lv_img_create_(p)          ((lvo (*)(lvo))(uintptr_t)SG_LV_IMG_CREATE)(p)
#define lv_img_set_src_(o, s)      ((void (*)(lvo, const void *))(uintptr_t)SG_LV_IMG_SRC)(o, s)
#endif

enum { PM_CLOSE = 1, PM_TAB0, PM_TAB1, PM_NEW, PM_BACK, PM_SAVE, PM_USE, PM_DUP, PM_DEL, PM_TILE0, PM_TILE1, PM_TILE2, PM_PRINT,
       PM_HBACK, PM_MLEFT, PM_MRIGHT, PM_MPROF };
#define PM_CFG   400                   /* + CFW settings row */
#define PM_UM    600                   /* resin editor: + layer row * 2 + (plus): its layer height */
#define PM_RDEL  640                   /* + layer row: remove it (two taps) */
#define PM_RADD  660                   /* add a layer height */
#define PM_NAME  100                   /* + row: use it (PM_NAME + PM_MAX: none / stock) */
#define PM_EDIT  200                   /* + row */
#define PM_STEP  300                   /* + field * 2 + (plus) */
#define PM_KILL  1000                  /* DELETE of the overlay */
#define PM_TKILL 1001                  /* DELETE of our Settings page */
#define PM_PKILL 1002                  /* DELETE of the print page button */
#define PM_BKILL 1003                  /* ... of the back arrow cover */
#define PM_CKILL 1004                  /* ... of the CFW settings tile */
#define PM_MKILL 1005                  /* ... of the Print mode page's box */
#define PM_MBKILL 1006                 /* ... of our button on the Print mode page */

enum { FK_TEMP = 1, FK_LAY, FK_MS, FK_NUM, FK_SPD, FK_ANG };
struct pm_f { int v, lo, hi, step, kind; char grp[24], lab[28]; };

static const unsigned char pm_mi[13] = {0, 3, 6, 4, 1, 5, 2, 9, 12, 10, 7, 11, 8};   /* field -> tilt value index (N, A..Y) */

static struct {
    int off;                           /* Settings tiles: 0 unchecked, 1 on, -1 off */
    int why;                           /* last Settings check: 0 tiles there, 1 other page, 2 container, 3 hidden, 4 tiles,
                                          5 place taken, 6 not the Settings menu */
    unsigned tiles_n, tick, pbtn_n;
    lvo tpage, tile[3], tname[3], tcont;   /* our Settings page, the tiles, their name labels, the container */
    char tshown[3][40];
    int cslot, blk[4];                 /* CFW tile on page 2's free slot; what took a place (container coordinates) */
    int opage;                         /* Settings page under our open menu */
    lvo pbtn;                          /* the print page's Profiles button */
    lvo bcatch;                        /* over the header's back arrow while a menu of ours is open */
    int cfg, cfg_read;                 /* CF_ bits */
    lvo bgo[2], bghid[2];              /* window 0 backgrounds made black, images we hid */
    lvo mbox, mimg, mlab, mpbtn, mplab;    /* Print mode page: box, its image, the mode name, our profiles button + text */
    int mshown;                        /* state shown there: -1 unknown, 0 low, 1 high, 2 custom */
    int mgone;                         /* the page's box was deleted: our button (a child of the screen) goes too */
    int h34;                           /* 1: our wrapper sits in the app's handler table for the Print mode page */
    lvo ghead[PM_RROWS];               /* resin editor: the layer height labels */
    int rdel_arm;                      /* layer row + 1 whose Remove was tapped once */
    lvo banner[2], gbar[4][2];         /* motion editor: stage banners, speed graph bars */
    lvo root, body, list, msgl, stl;   /* overlay, its content, scroll list, message / status lines */
    lvo vlab[PM_FMAX];
    lvo cont;                          /* the Settings container the overlay is in (scrolling off while open) */
    int cont_scroll, ctx;              /* ctx 1 Settings, 2 file details popup, 3 print page, 4 Print mode page */
    int w, h, tab, view;               /* tab 0 resin 1 motion 2 CFW settings; view 0 list 1 editor */
    int q[16];
    unsigned qh, qt;
    char names[PM_MAX][40];
    int n, sel[PM_MAX + 1];
    char ename[40];                    /* editor */
    int nf, dirty, eact, del_arm;
    struct pm_f f[PM_FMAX];
    int nrow, um[PM_RROWS], wb[PM_RROWS], wn[PM_RROWS];
    char err[96];
} pm;

static void pm_forget(void)
{
    pm.root = pm.body = pm.list = pm.msgl = pm.stl = pm.cont = NULL;
    memset(pm.vlab, 0, sizeof pm.vlab);
    memset(pm.banner, 0, sizeof pm.banner);
    memset(pm.gbar, 0, sizeof pm.gbar);
    memset(pm.ghead, 0, sizeof pm.ghead);
    pm.qh = pm.qt = 0;
}

static void pm_do(int u);
static void pm_mode_show(void);

static void pm_ev(void *e)
{
    int code = (int)(HW((uintptr_t)e + 8) & ~0x80u);
    int u = (int)HW((uintptr_t)e + 12);
    if (code == EV_DELETE) {
        if (u == PM_KILL)
            pm_forget();
        else if (u == PM_TKILL)
            pm.tpage = pm.tile[0] = pm.tile[1] = pm.tname[0] = pm.tname[1] = pm.tcont = NULL;
        else if (u == PM_PKILL)
            pm.pbtn = NULL;
        else if (u == PM_BKILL)
            pm.bcatch = NULL;
        else if (u == PM_CKILL)
            pm.tile[2] = pm.tname[2] = NULL;
        else if (u == PM_MKILL) {
            pm.mbox = pm.mimg = pm.mlab = NULL;
            pm.mgone = 1;
        } else if (u == PM_MBKILL)
            pm.mpbtn = pm.mplab = NULL;
        return;
    }
    if (code == EV_CLICKED && (u == PM_MLEFT || u == PM_MRIGHT)) {
        pm_do(u);                                     /* now, after the app's own callback: its icon is never drawn */
        pm_mode_show();
        return;
    }
    if (code == EV_LONGREP && !(u >= PM_STEP && u < PM_STEP + 2 * PM_FMAX))
        return;
    if ((code == EV_CLICKED || code == EV_LONGREP) && pm.qt - pm.qh < 16)
        pm.q[pm.qt++ & 15] = u;
}

/* ---- CFW settings: switch files ---- */
static const char *const pm_cff[PM_NCFG] = {"stockbg", "prbtn_off", "pickbtn_off", "pmode_off"};

static void pm_cfg_load(void)
{
    char path[200];
    pm.cfg = 0;
    for (int i = 0; i < PM_NCFG; i++) {
        snprintf(path, sizeof path, "%s/%s", PM_CFGDIR, pm_cff[i]);
        if (access(path, F_OK) == 0)
            pm.cfg |= 1 << i;
    }
    pm.cfg_read = 1;
}

static int pm_cfg_set(int i, int on)                  /* on = the file is there */
{
    char path[200];
    int fd;
    snprintf(path, sizeof path, "%s/%s", PM_CFGDIR, pm_cff[i]);
    if (on) {
        if ((fd = real_open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644)) < 0)
            return 0;
        real_close(fd);
        pm.cfg |= 1 << i;
    } else {
        if (unlink(path) != 0 && access(path, F_OK) == 0)
            return 0;
        pm.cfg &= ~(1 << i);
    }
    return 1;
}

static void pm_msg(const char *t)
{
    snprintf(pm.err, sizeof pm.err, "%s", t);
    if (pm.msgl)
        lv_label_set_text_(pm.msgl, pm.err);
}

/* ---- files ---- */
static const char *pm_dir(int kind) { return kind ? "tiltprofiles" : "resins"; }

static int pm_read(int kind, const char *name, char *buf, size_t len)
{
    char path[200];
    int fd;
    ssize_t r;
    snprintf(path, sizeof path, "%s/%s/%s.txt", sg_csvdir, pm_dir(kind), name);
    fd = real_open(path, O_RDONLY | O_CLOEXEC);
    r = fd >= 0 ? read(fd, buf, len - 1) : -1;
    if (fd >= 0)
        real_close(fd);
    buf[r > 0 ? r : 0] = 0;
    return r > 0;
}

static int pm_write(int kind, const char *name, const char *text)
{
    char path[200], tmp[200];
    int fd, ok;
    size_t l = strlen(text);
    snprintf(path, sizeof path, "%s/%s", sg_csvdir, pm_dir(kind));
    mkdir(path, 0755);
    snprintf(tmp, sizeof tmp, "%s/%s/.touch.tmp", sg_csvdir, pm_dir(kind));
    snprintf(path, sizeof path, "%s/%s/%s.txt", sg_csvdir, pm_dir(kind), name);
    if ((fd = real_open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644)) < 0)
        return 0;
    ok = write(fd, text, l) == (ssize_t)l;
    real_close(fd);
    if (!ok || rename(tmp, path) != 0) {
        unlink(tmp);
        return 0;
    }
    return 1;
}

static int pm_exists(int kind, const char *name)
{
    char path[200];
    snprintf(path, sizeof path, "%s/%s/%s.txt", sg_csvdir, pm_dir(kind), name);
    return access(path, F_OK) == 0;
}

static int pm_cmp(const void *a, const void *b) { return strcmp((const char *)a, (const char *)b); }

static void pm_scan(int kind)
{
    char path[200];
    DIR *d;
    struct dirent *e;
    pm.n = 0;
    snprintf(path, sizeof path, "%s/%s", sg_csvdir, pm_dir(kind));
    if (!(d = opendir(path)))
        return;
    while ((e = readdir(d)) && pm.n < PM_MAX) {
        size_t l = strlen(e->d_name);
        if (l > 4 && l - 4 < sizeof pm.names[0] && strcmp(e->d_name + l - 4, ".txt") == 0) {
            memcpy(pm.names[pm.n], e->d_name, l - 4);
            pm.names[pm.n][l - 4] = 0;
            if (rp_name_ok(pm.names[pm.n]))
                pm.n++;
        }
    }
    closedir(d);
    qsort(pm.names, (size_t)pm.n, sizeof pm.names[0], pm_cmp);
}

/* the next line of b: copied to ln (cut at len - 1), returns the rest */
static const char *pm_line(const char *b, char *ln, size_t len)
{
    size_t i = 0;
    while (*b && *b != '\n') {
        if (i + 1 < len)
            ln[i++] = *b;
        b++;
    }
    ln[i] = 0;
    return *b ? b + 1 : b;
}

/* the numbers of a line (up to max): count */
static int pm_nums(const char *s, int *v, int max)
{
    int k = 0;
    while (*s) {
        if (*s >= '0' && *s <= '9') {
            long x = 0;
            while (*s >= '0' && *s <= '9' && x < 100000000)
                x = x * 10 + (*s++ - '0');
            if (k < max)
                v[k] = (int)x;
            k++;
        } else {
            s++;
        }
    }
    return k;
}

/* tilt profile text -> N, A..Y; 1 = complete and in range */
static int pm_tparse(const char *b, int D[13])
{
    char ln[96];
    int seen = 0;
    double dv[13];
    memset(D, 0, 13 * sizeof D[0]);
    while (*b) {
        int v[3], st, mv;
        b = pm_line(b, ln, sizeof ln);
        if (ln[0] == 'n' && ln[1] == ' ') {
            if (pm_nums(ln, v, 1) == 1) {
                D[0] = v[0];
                seen |= 1;
            }
            continue;
        }
        st = strncmp(ln, "slow ", 5) == 0 ? 0 : strncmp(ln, "fast ", 5) == 0 ? 1 : -1;
        mv = st < 0 ? -1 : strncmp(ln + 5, "release ", 8) == 0 ? 0 : strncmp(ln + 5, "return ", 7) == 0 ? 1 : -1;
        if (mv < 0 || pm_nums(ln, v, 3) != 3)
            continue;
        for (int k = 0; k < 3; k++)                   /* fields 1 + 6 st + 3 mv + k */
            D[pm_mi[1 + 6 * st + 3 * mv + k]] = v[k];
        seen |= 2 << (2 * st + mv);
    }
    for (int i = 0; i < 13; i++)
        dv[i] = D[i];
    return seen == 31 && tp_valid(dv);
}

static int pm_tlive(int D[13])                        /* custom tilt speeds on: their values */
{
    int ok;
    pthread_mutex_lock(&t_lock);
    ok = tc_on && tc_have;
    for (int i = 0; i < 13; i++)
        D[i] = (int)tc_v[i];
    pthread_mutex_unlock(&t_lock);
    return ok;
}

/* the motion profile in use: its name, "stock" (custom speeds off) or "custom" (values of no saved profile) */
static void pm_mname(char *out, size_t len)
{
    int L[13], D[13];
    char buf[1024];
    if (!pm_tlive(L)) {
        snprintf(out, len, "stock");
        return;
    }
    pm_scan(1);
    for (int i = 0; i < pm.n; i++)
        if (pm_read(1, pm.names[i], buf, sizeof buf) && pm_tparse(buf, D) && memcmp(D, L, sizeof D) == 0) {
            snprintf(out, len, "%s", pm.names[i]);
            return;
        }
    snprintf(out, len, "custom");
}

/* ---- editor fields ---- */
static void pm_fset(int i, int v, int lo, int hi, int step, int kind, const char *grp, const char *lab)
{
    struct pm_f *f = &pm.f[i];
    f->v = v < lo ? lo : v > hi ? hi : v;
    f->lo = lo;
    f->hi = hi;
    f->step = step;
    f->kind = kind;
    snprintf(f->grp, sizeof f->grp, "%s", grp);
    snprintf(f->lab, sizeof f->lab, "%s", lab);
}

static void pm_resin_fields(int tpre, int tprint, int nb, int nt)
{
    char g[24];
    pm_fset(0, tpre, 19, 50, 1, FK_TEMP, "HEATER (blank = heater card)", "Pre-heat");
    pm_fset(1, tprint, 19, 50, 1, FK_TEMP, "HEATER (blank = heater card)", "Print\ntemp");
    pm_fset(2, nb, -1, RP_LAYMAX, 1, FK_LAY, "LAYER COUNTS", "Bottom\nlayers");
    pm_fset(3, nt, -1, RP_LAYMAX, 1, FK_LAY, "LAYER COUNTS", "Transition\nlayers");
    for (int r = 0; r < pm.nrow; r++) {
        snprintf(g, sizeof g, "%d.%03d MM LAYERS", pm.um[r] / 1000, pm.um[r] % 1000);
        pm_fset(4 + 2 * r, pm.f[4 + 2 * r].v, 0, 60000, 500, FK_MS, g, "Bottom\ntime");
        pm_fset(5 + 2 * r, pm.f[5 + 2 * r].v, 0, 60000, 100, FK_MS, g, "Normal\ntime");
    }
    pm.nf = 4 + 2 * pm.nrow;
}

static void pm_rparse(const char *b)
{
    char ln[128];
    int tpre = 0, tprint = 0, nb = -1, nt = -1;
    pm.nrow = 0;
    while (*b) {
        int v[5], k;
        b = pm_line(b, ln, sizeof ln);
        if (strncmp(ln, "preheat ", 8) == 0 || strncmp(ln, "printtemp ", 10) == 0 ||
            strncmp(ln, "bottom ", 7) == 0 || strncmp(ln, "transition ", 11) == 0) {
            if (pm_nums(ln, v, 1) != 1)
                continue;
            if (ln[0] == 'b')
                nb = v[0];
            else if (ln[0] == 't')
                nt = v[0];
            else if (ln[1] == 'r' && ln[2] == 'e')
                tpre = v[0];
            else
                tprint = v[0];
            continue;
        }
        k = pm_nums(ln, v, 5);
        if ((k == 3 || k == 5) && v[0] >= 1 && v[0] <= 2000 && pm.nrow < PM_RROWS) {
            pm.um[pm.nrow] = v[0];
            pm.f[4 + 2 * pm.nrow].v = v[1];
            pm.f[5 + 2 * pm.nrow].v = v[2];
            pm.wb[pm.nrow] = k == 5 ? v[3] : 0;
            pm.wn[pm.nrow] = k == 5 ? v[4] : 0;
            pm.nrow++;
        }
    }
    pm_resin_fields(tpre >= 20 ? tpre : 19, tprint >= 20 ? tprint : 19, nb, nt);
}

static void pm_motion_fields(const int D[13])
{
    pm_fset(0, D[0], 0, T_NMAX, 1, FK_NUM, "STAGES", "Slow stage\nlayers");
    for (int m = 0; m < 4; m++) {
        pm_fset(1 + 3 * m, D[pm_mi[1 + 3 * m]], 10, 144, 2, FK_SPD, "", "Speed");
        pm_fset(2 + 3 * m, D[pm_mi[2 + 3 * m]], 0, 120, 2, FK_ANG, "", "Change\nat angle");
        pm_fset(3 + 3 * m, D[pm_mi[3 + 3 * m]], 10, 144, 2, FK_SPD, "", "Then");
    }
    pm.nf = 13;
}

static void pm_mvals(int D[13])
{
    for (int i = 0; i < 13; i++)
        D[pm_mi[i]] = pm.f[i].v;
}

static void pm_ftext(int i, char *t, size_t len)
{
    const struct pm_f *f = &pm.f[i];
    switch (f->kind) {
    case FK_TEMP: if (f->v <= f->lo) snprintf(t, len, "card"); else snprintf(t, len, "%d °C", f->v); break;
    case FK_LAY:  if (f->v < 0) snprintf(t, len, "file"); else snprintf(t, len, "%d", f->v); break;
    case FK_MS:   snprintf(t, len, "%.1f s", f->v / 1000.0); break;
    case FK_SPD:
        if (pm.tab == 1 && i % 3 == 0 && pm.f[i - 1].v == 0)
            snprintf(t, len, "same");
        else
            snprintf(t, len, "%d °/s", f->v);
        break;
    case FK_ANG:  if (f->v == 0) snprintf(t, len, "off"); else snprintf(t, len, "%d°", f->v); break;
    default:      snprintf(t, len, "%d", f->v); break;
    }
}

static void pm_fshow(int i)
{
    char t[24];
    if (i >= 0 && i < pm.nf && pm.vlab[i]) {
        pm_ftext(i, t, sizeof t);
        lv_label_set_text_(pm.vlab[i], t);
    }
}

/* the speed graph of motion move m (0 slow release, 1 slow return, 2 fast release, 3 fast return): speed over the angle */
static void pm_graph(int m)
{
    int a = pm.f[2 + 3 * m].v, v1 = pm.f[1 + 3 * m].v, v2 = a ? pm.f[3 + 3 * m].v : v1;
    int xs = a ? a * PM_GW / 140 : PM_GW, h1 = 4 + v1 * (PM_GH - 4) / 144, h2 = 4 + v2 * (PM_GH - 4) / 144;
    if (!pm.gbar[m][0] || !pm.gbar[m][1])
        return;
    lv_obj_set_pos_(pm.gbar[m][0], 0, PM_GH - h1);
    lv_obj_set_size_(pm.gbar[m][0], xs, h1);
    if (a) {
        lv_obj_clear_flag_(pm.gbar[m][1], F_HIDDEN);
        lv_obj_set_pos_(pm.gbar[m][1], xs, PM_GH - h2);
        lv_obj_set_size_(pm.gbar[m][1], PM_GW - xs, h2);
    } else {
        lv_obj_add_flag_(pm.gbar[m][1], F_HIDDEN);
    }
}

static void pm_banner_text(int k, char *t, size_t len)
{
    int n = pm.f[0].v;
    if (k == 0)
        snprintf(t, len, n ? "SLOW STAGE  ·  layers 1 - %d" : "SLOW STAGE  ·  not used (0 layers)", n);
    else
        snprintf(t, len, "FAST STAGE  ·  from layer %d", n + 1);
}

static void pm_status(void)
{
    char t[96];
    snprintf(t, sizeof t, "%s%s%s", pm.eact ? "In use" : "Not in use", pm.dirty ? " · changed: Save keeps it" : "",
             pm.ctx == 3 && pm.eact ? (pm.tab ? " · live: next tilt" : " · live: next layer") : "");
    if (pm.stl)
        lv_label_set_text_(pm.stl, t);
}

static void pm_umtext(int r, char *t, size_t len)
{
    snprintf(t, len, "%d.%03d MM LAYERS", pm.um[r] / 1000, pm.um[r] % 1000);
}

static int pm_umused(int um, int except)
{
    for (int r = 0; r < pm.nrow; r++)
        if (r != except && pm.um[r] == um)
            return 1;
    return 0;
}

/* layer row r: height -/+ 5 um (10 - 300 um), skipping heights another row has */
static void pm_umstep(int r, int dir)
{
    int v = pm.um[r];
    char t[32];
    if (r < 0 || r >= pm.nrow)
        return;
    do
        v += 5 * dir;
    while (v >= 10 && v <= 300 && pm_umused(v, r));
    if (v < 10 || v > 300)
        return;
    pm.um[r] = v;
    pm_umtext(r, t, sizeof t);
    snprintf(pm.f[4 + 2 * r].grp, sizeof pm.f[0].grp, "%.23s", t);
    snprintf(pm.f[5 + 2 * r].grp, sizeof pm.f[0].grp, "%.23s", t);
    if (pm.ghead[r])
        lv_label_set_text_(pm.ghead[r], t);
    pm.dirty = 1;
    pm_status();
}

/* a new layer height: the first common one not there yet, times of the nearest row */
static int pm_radd(void)
{
    static const int cand[] = {50, 30, 20, 40, 25, 35, 45, 60, 70, 80, 100, 15, 10, 75, 90, 120, 150, 200, 250, 300};
    int um = 0, near = 0, r = pm.nrow;
    if (pm.nrow >= PM_RROWS)
        return 0;
    for (unsigned k = 0; k < sizeof cand / sizeof cand[0] && !um; k++)
        if (!pm_umused(cand[k], -1))
            um = cand[k];
    if (!um)
        return 0;
    for (int k = 1; k < pm.nrow; k++)
        if (abs(pm.um[k] - um) < abs(pm.um[near] - um))
            near = k;
    pm.um[r] = um;
    pm.f[4 + 2 * r].v = pm.nrow ? pm.f[4 + 2 * near].v : 30000;
    pm.f[5 + 2 * r].v = pm.nrow ? pm.f[5 + 2 * near].v : 2500;
    pm.wb[r] = pm.wn[r] = 0;
    pm.nrow++;
    pm_resin_fields(pm.f[0].v, pm.f[1].v, pm.f[2].v, pm.f[3].v);
    pm.dirty = 1;
    return 1;
}

static void pm_rdel(int r)
{
    if (r < 0 || r >= pm.nrow || pm.nrow <= 1)
        return;
    for (int k = r; k < pm.nrow - 1; k++) {
        pm.um[k] = pm.um[k + 1];
        pm.wb[k] = pm.wb[k + 1];
        pm.wn[k] = pm.wn[k + 1];
        pm.f[4 + 2 * k].v = pm.f[6 + 2 * k].v;
        pm.f[5 + 2 * k].v = pm.f[7 + 2 * k].v;
    }
    pm.nrow--;
    pm_resin_fields(pm.f[0].v, pm.f[1].v, pm.f[2].v, pm.f[3].v);
    pm.dirty = 1;
}

static void pm_step(int i, int dir)
{
    struct pm_f *f = &pm.f[i];
    int v = f->v;
    if (i < 0 || i >= pm.nf)
        return;
    if (f->kind == FK_ANG) {
        v = dir < 0 && v <= 10 ? 0 : dir > 0 && v < 10 ? 10 : v + 2 * dir;
        if (v > 120)
            v = 120;
        if (v == 0)                                   /* one speed: the speed after = the speed */
            pm.f[i + 1].v = pm.f[i - 1].v;
    } else {
        if (f->kind == FK_SPD && i % 3 == 0 && pm.f[i - 1].v == 0)
            return;                                   /* "same" */
        v += dir * f->step;
        v = v < f->lo ? f->lo : v > f->hi ? f->hi : v;
        if (f->kind == FK_SPD && i % 3 == 1 && pm.f[i + 1].v == 0)
            pm.f[i + 2].v = v;
    }
    if (v == f->v)
        return;
    f->v = v;
    pm.dirty = 1;
    pm_fshow(i);
    if (pm.tab == 1 && i > 0) {
        int m = (i - 1) / 3;
        for (int k = 1; k <= 3; k++)
            pm_fshow(3 * m + k);
        pm_graph(m);
    } else if (pm.tab == 1) {
        char t[48];
        for (int k = 0; k < 2; k++)
            if (pm.banner[k]) {
                pm_banner_text(k, t, sizeof t);
                lv_label_set_text_(pm.banner[k], t);
            }
    }
    pm_status();
}

static int pm_save(void)
{
    char t[1200];
    int n = 0;
    if (pm.tab == 0) {
        if (pm.f[2].v >= 0)
            n += snprintf(t + n, sizeof t - (size_t)n, "bottom %d\n", pm.f[2].v);
        if (pm.f[3].v >= 0)
            n += snprintf(t + n, sizeof t - (size_t)n, "transition %d\n", pm.f[3].v);
        if (pm.f[0].v >= 20)
            n += snprintf(t + n, sizeof t - (size_t)n, "preheat %d\n", pm.f[0].v);
        if (pm.f[1].v >= 20)
            n += snprintf(t + n, sizeof t - (size_t)n, "printtemp %d\n", pm.f[1].v);
        int ord[PM_RROWS];
        for (int r = 0; r < pm.nrow; r++) {                       /* thinnest first */
            int k = r;
            for (; k > 0 && pm.um[ord[k - 1]] > pm.um[r]; k--)
                ord[k] = ord[k - 1];
            ord[k] = r;
        }
        for (int j = 0; j < pm.nrow && n < (int)sizeof t - 64; j++) {
            int r = ord[j];
            n += snprintf(t + n, sizeof t - (size_t)n, "%d %d %d %d %d\n", pm.um[r], pm.f[4 + 2 * r].v, pm.f[5 + 2 * r].v,
                          pm.wb[r], pm.wn[r]);
        }
    } else {
        int D[13];
        pm_mvals(D);
        n = snprintf(t, sizeof t, "# saturn4-fw tilt profile: stage move first angle then (deg/s, deg, deg/s)\nn %d\n"
                     "slow release %d %d %d\nslow return %d %d %d\nfast release %d %d %d\nfast return %d %d %d\n", D[0],
                     D[3], D[6], D[4], D[1], D[5], D[2], D[9], D[12], D[10], D[7], D[11], D[8]);
    }
    if (n <= 0 || !pm_write(pm.tab, pm.ename, t)) {
        pm_msg("saving failed (data partition?)");
        return 0;
    }
    pm.dirty = 0;
    return 1;
}

/* use a profile: resin by name ("off" = none), motion by values (NULL = stock speeds). 1 = done, else the message is set */
static int pm_use_resin(const char *name)
{
    char res[160] = "ok";
    sgexpo_resin_cmd(name, res, sizeof res);
    if (strncmp(res, "error", 5) == 0) {
        pm_msg(res + (res[5] == ':' ? 7 : 5));
        return 0;
    }
    return 1;
}

static int pm_use_motion(const int *D)
{
    char c[160], res[160] = "ok";
    if (!D) {
        sgtilt_mode_cmd("0", res, sizeof res);
    } else {
        int n = 0;
        for (int i = 0; i < 13; i++)
            n += snprintf(c + n, sizeof c - (size_t)n, "%s%d", i ? " " : "", D[i]);
        sgtilt_cmd(c, res, sizeof res);
        if (strncmp(res, "error", 5) != 0)
            sgtilt_mode_cmd("1", res, sizeof res);
    }
    if (strncmp(res, "error", 5) == 0) {
        pm_msg(res + (res[5] == ':' ? 7 : 5));
        return 0;
    }
    return 1;
}

/* ---- drawing ---- */
static lvo pm_btn(lvo parent, int x, int y, int w, int h, int sel, int code, int size, const char *t)
{
    lvo b = lv_btn_create_(parent);
    if (!b)
        return NULL;
    lv_obj_set_pos_(b, x, y);
    lv_obj_set_size_(b, w, h);
    pk_box(b, sel ? C_SEL : C_BOX, sel ? C_SELLINE : C_BOXLINE, 8);
    lv_obj_add_event_cb_(b, pm_ev, EV_CLICKED, (void *)(uintptr_t)code);
    if (code >= PM_STEP && code < PM_STEP + 2 * PM_FMAX)
        lv_obj_add_event_cb_(b, pm_ev, EV_LONGREP, (void *)(uintptr_t)code);
    pk_label(b, size, C_WHITE, 1, t);
    return b;
}

static lvo pm_text(lvo parent, int x, int y, int size, uint32_t color, const char *t)
{
    lvo l = pk_label(parent, size, color, 0, t);
    if (l)
        lv_obj_set_pos_(l, x, y);
    return l;
}

static lvo pm_area(lvo parent, int x, int y, int w, int h)
{
    lvo o = lv_obj_create_(parent);
    if (!o)
        return NULL;
    lv_obj_set_pos_(o, x, y);
    lv_obj_set_size_(o, w, h);
    pk_box(o, C_PANEL, 0, 0);
    lv_obj_set_style_(o, S_BG_OPA, 0);
    return o;
}

static void pm_list_view(void)
{
    const int P = 16, W = pm.w - 2 * P, bw = (W - 12) / 2;
    char cur[40] = "", buf[1024];
    int L[13], D[13], live = 0, any = 0;
    pm_scan(pm.tab);
    if (pm.tab == 0)
        pk_cur(cur, sizeof cur);
    else
        live = pm_tlive(L);
    for (int i = 0; i < pm.n; i++) {
        pm.sel[i] = pm.tab == 0 ? strcmp(cur, pm.names[i]) == 0 :
                    live && pm_read(1, pm.names[i], buf, sizeof buf) && pm_tparse(buf, D) && memcmp(D, L, sizeof D) == 0;
        any |= pm.sel[i];
    }
    if (pm.ctx == 1) {                                /* opened by its own Settings tile: a title, no tabs */
        pm_text(pm.body, P, 22, 0x1c, C_WHITE, pm.tab ? "Motion profiles" : "Resin profiles");
    } else {
        pm_btn(pm.body, P, 12, bw, 56, pm.tab == 0, PM_TAB0, 0x18, "Resin profiles");
        pm_btn(pm.body, P + bw + 12, 12, bw, 56, pm.tab == 1, PM_TAB1, 0x18, "Motion profiles");
    }
    pm_text(pm.body, P, 78, 0x12, C_GREY, pm.tab == 1 && live && !any ? "In use: custom values (no saved profile). Tap a name to use it." :
            "Tap a name to use it, Edit to change it.");
    if (!(pm.list = pm_area(pm.body, P, 106, W, pm.h - 106 - 112)))
        return;
    for (int i = 0; i <= pm.n; i++) {
        int none = i == pm.n;
        pm_btn(pm.list, 0, i * 68, none ? W : W - 108, 60, none ? (pm.tab == 0 ? !cur[0] : !live) : pm.sel[i],
               none ? PM_NAME + PM_MAX : PM_NAME + i, 0x18,
               none ? (pm.tab == 0 ? "No profile (file settings)" : "Stock speeds (custom off)") : pm.names[i]);
        if (!none)
            pm_btn(pm.list, W - 100, i * 68, 100, 60, 0, PM_EDIT + i, 0x18, "Edit");
    }
    pm.msgl = pm_text(pm.body, P, pm.h - 100, 0x12, C_ERR, pm.err);
    pm_btn(pm.body, P, pm.h - 72, bw, 56, 0, PM_NEW, 0x18, "+ New");
    pm_btn(pm.body, P + bw + 12, pm.h - 72, bw, 56, 0, PM_CLOSE, 0x18, "Close");
}

/* a heading over a group of rows: h high */
static void pm_head(lvo list, int y, int W, int h, uint32_t bg, uint32_t line, int size, uint32_t color, const char *t, lvo *lab)
{
    lvo o = pm_area(list, 0, y, W, h), l;
    if (!o)
        return;
    if (bg) {
        pk_box(o, bg, line, 8);
        lv_obj_set_style_(o, S_BORDER_W, 2);
    }
    if ((l = pm_text(o, 12, (h - size - 6) / 2, size, color, t)) && lab)
        *lab = l;
}

/* the header of a motion move: name, direction, speed graph */
static void pm_move_head(lvo list, int y, int W, int m)
{
    static const char *const nm[2] = {"RELEASE  (down)", "RETURN  (up)"}, *const dir[2] = {"tilt 0° to 140°", "tilt 140° to 0°"};
    uint32_t c = m < 2 ? C_SLOW : C_FAST;
    lvo g;
    pm_text(list, 12, y + 10, 0x18, C_WHITE, nm[m & 1]);
    pm_text(list, 12, y + 40, 0x12, C_GREY, dir[m & 1]);
    if (!(g = pm_area(list, W - PM_GW - 14, y + 6, PM_GW + 4, PM_GH + 4)))
        return;
    pk_box(g, C_BOX, C_BOXLINE, 4);
    lv_obj_set_style_(g, S_PAD_L, 1);
    lv_obj_set_style_(g, S_PAD_T, 1);
    lv_obj_clear_flag_(g, F_SCROLL);
    for (int k = 0; k < 2; k++)
        if ((pm.gbar[m][k] = lv_obj_create_(g))) {
            pk_box(pm.gbar[m][k], c, 0, 0);
            if (k)
                lv_obj_set_style_(pm.gbar[m][k], S_BG_OPA, 170);
            lv_obj_clear_flag_(pm.gbar[m][k], F_SCROLL);
            lv_obj_clear_flag_(pm.gbar[m][k], F_CLICK);
        }
    pm_text(list, W - PM_GW - 14, y + PM_GH + 12, 0x12, C_GREY, "0°   speed over angle   140°");
    pm_graph(m);
}

static void pm_edit_view(void)
{
    const int P = 16, W = pm.w - 2 * P, b2 = (W - 12) / 2, b3 = (W - 24) / 3;
    const int LW = 112, BW = 58, VW = W - LW - 2 * BW - 12;      /* label | - | value | + : the value as wide as fits */
    char t[48];
    int y = 0;
    pm_text(pm.body, P, 10, 0x1c, C_WHITE, pm.ename);
    pm.stl = pm_text(pm.body, P, 48, 0x12, C_GREY, "");
    pm_status();
    if (!(pm.list = pm_area(pm.body, P, 76, W, pm.h - 76 - 150)))
        return;
    for (int i = 0; i < pm.nf; i++) {
        lvo v;
        int two = strchr(pm.f[i].lab, '\n') != NULL;
        if (pm.tab == 1 && (i == 1 || i == 7)) {               /* stage banner */
            int k = i == 7;
            y += k ? 14 : 6;
            pm_banner_text(k, t, sizeof t);
            pm_head(pm.list, y, W, 46, k ? C_FASTBG : C_SLOWBG, k ? C_FAST : C_SLOW, 0x18, C_WHITE, t, &pm.banner[k]);
            y += 52;
        }
        if (pm.tab == 1 && i > 0 && (i - 1) % 3 == 0) {         /* move header + graph */
            pm_move_head(pm.list, y, W, (i - 1) / 3);
            y += PM_GH + 34;
        } else if (pm.tab == 0 && i >= 4 && (i - 4) % 2 == 0) { /* a layer height: - / + / Remove */
            int r = (i - 4) / 2, xr = W - 108;
            y += 12;
            pm_umtext(r, t, sizeof t);
            pm.ghead[r] = pm_text(pm.list, 0, y + 14, 0x16, C_SELLINE, t);
            if (pm.nrow > 1)
                pm_btn(pm.list, xr, y, 108, 48, 0, PM_RDEL + r, 0x16, pm.rdel_arm == r + 1 ? "Sure?" : "Remove");
            else
                xr = W + 8;
            pm_btn(pm.list, xr - 8 - 52, y, 52, 48, 0, PM_UM + 2 * r + 1, 0x1c, "+");
            pm_btn(pm.list, xr - 2 * (8 + 52), y, 52, 48, 0, PM_UM + 2 * r, 0x1c, "-");
            y += 56;
        } else if (pm.f[i].grp[0] && (i == 0 || strcmp(pm.f[i].grp, pm.f[i - 1].grp) != 0)) {
            if (i)
                y += 8;
            pm_text(pm.list, 0, y + 6, 0x16, pm.tab ? C_GREY : C_SELLINE, pm.f[i].grp);
            y += 36;
        }
        pm_text(pm.list, pm.tab && i ? 12 : 0, y + (two ? 4 : 16), 0x16, C_WHITE, pm.f[i].lab);
        pm_btn(pm.list, LW, y + 4, BW, 54, 0, PM_STEP + 2 * i, 0x1c, "-");
        if ((v = pm_area(pm.list, LW + BW + 6, y + 4, VW, 54))) {
            pk_box(v, C_BOX, C_BOXLINE, 8);
            lv_obj_clear_flag_(v, F_SCROLL);
            pm_ftext(i, t, sizeof t);
            pm.vlab[i] = pk_label(v, 0x1c, C_WHITE, 1, t);
        }
        pm_btn(pm.list, W - BW, y + 4, BW, 54, 0, PM_STEP + 2 * i + 1, 0x1c, "+");
        y += 62;
    }
    if (pm.tab == 0 && pm.nrow < PM_RROWS)
        pm_btn(pm.list, 0, y + 16, W, 56, 0, PM_RADD, 0x18, "+ Add layer height");
    pm.msgl = pm_text(pm.body, P, pm.h - 146, 0x12, C_ERR, pm.err);
    pm_btn(pm.body, P, pm.h - 124, b2, 54, 0, PM_SAVE, 0x18, "Save");
    pm_btn(pm.body, P + b2 + 12, pm.h - 124, b2, 54, pm.eact, PM_USE, 0x18, pm.eact ? "In use" : "Use this");
    pm_btn(pm.body, P, pm.h - 64, b3, 54, 0, PM_DUP, 0x18, "Duplicate");
    pm_btn(pm.body, P + b3 + 12, pm.h - 64, b3, 54, 0, PM_DEL, 0x18, pm.del_arm ? "Sure?" : "Delete");
    pm_btn(pm.body, P + 2 * (b3 + 12), pm.h - 64, b3, 54, 0, PM_BACK, 0x18, "Back");
}

/* "saturn4-fw mod V1.19 (...)" -> "V1.19" */
static void pm_version(char *out, size_t len)
{
    char b[200], *v, *e;
    int fd, n;
    snprintf(out, len, "?");
    snprintf(b, sizeof b, "%s/VERSION", PM_CFGDIR);
    if ((fd = real_open(b, O_RDONLY, 0)) < 0)
        return;
    n = (int)read(fd, b, sizeof b - 1);
    real_close(fd);
    b[n > 0 ? n : 0] = 0;
    if (!(v = strstr(b, " V")))
        return;
    v++;
    for (e = v; *e && *e != ' ' && *e != '\n' && *e != '\r'; e++)
        ;
    *e = 0;
    snprintf(out, len, "%s", v);
}

/* the printer's address (WiFi, else wired) */
static void pm_ip(char *out, size_t len)
{
    static const char *const ifs[2] = {"wlan0", "eth0"};
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    out[0] = 0;
    for (int k = 0; s >= 0 && k < 2 && !out[0]; k++) {
        struct ifreq r;
        memset(&r, 0, sizeof r);
        snprintf(r.ifr_name, sizeof r.ifr_name, "%s", ifs[k]);
        if (ioctl(s, SIOCGIFADDR, &r) == 0) {
            const unsigned char *a = (const unsigned char *)&((struct sockaddr_in *)(void *)&r.ifr_addr)->sin_addr;
            snprintf(out, len, "%u.%u.%u.%u", a[0], a[1], a[2], a[3]);
        }
    }
    if (s >= 0)
        real_close(s);
}

static void pm_cfg_view(void)
{
    static const char *const nm[PM_NCFG] = {"Plain background", "Profiles button while printing", "RESIN / MOTION on files",
                                            "Custom print mode"};
    static const char *const ds[PM_NCFG] = {"hides the stock dotted wallpaper", "print screen: live resin / motion changes",
                                            "button in the file details window", "Print mode: third choice, your motion profile"};
    const int P = 16, W = pm.w - 2 * P;
    char v[24], ip[24], t[80];
    pm_version(v, sizeof v);
    pm_ip(ip, sizeof ip);
    pm_text(pm.body, P, 14, 0x1c, C_WHITE, "CFW settings");
    snprintf(t, sizeof t, "saturn4-fw mod %s", v);
    pm_text(pm.body, P, 58, 0x16, C_GREY, t);
    snprintf(t, sizeof t, ip[0] ? "Dashboard: http://%s:3030" : "Dashboard: no network%s", ip);
    pm_text(pm.body, P, 88, 0x16, C_GREY, t);
    for (int i = 0; i < PM_NCFG; i++) {
        int y = 136 + 92 * i, on = !(pm.cfg & 1 << i);
        pm_text(pm.body, P, y + 6, 0x18, C_WHITE, nm[i]);
        pm_text(pm.body, P, y + 40, 0x12, C_GREY, ds[i]);
        pm_btn(pm.body, P + W - 112, y + 4, 112, 60, on, PM_CFG + i, 0x18, on ? "On" : "Off");
    }
    pm.msgl = pm_text(pm.body, P, pm.h - 100, 0x12, C_ERR, pm.err);
    pm_btn(pm.body, P, pm.h - 72, W, 56, 0, PM_CLOSE, 0x18, "Close");
}

static void pm_render(void)
{
    if (!pm.root)
        return;
    if (pm.body)
        lv_obj_del_(pm.body);
    pm.body = pm.list = pm.msgl = pm.stl = NULL;
    memset(pm.vlab, 0, sizeof pm.vlab);
    if (!(pm.body = pm_area(pm.root, 0, 0, pm.w, pm.h)))
        return;
    lv_obj_clear_flag_(pm.body, F_SCROLL);
    if (pm.view)
        pm_edit_view();
    else if (pm.tab == 2)
        pm_cfg_view();
    else
        pm_list_view();
}

static void pm_close(void)
{
    lvo r = pm.root;
    if (!r)
        return;
    if (pm.cont && pm.cont_scroll)
        lv_obj_add_flag_(pm.cont, F_SCROLL);
    pm_forget();
    lv_obj_del_(r);
}

static void pm_open(lvo parent, int x, int y, int w, int h, int tab, int ctx, lvo cont)
{
    pm_close();
    if (!(pm.root = lv_obj_create_(parent)))
        return;
    lv_obj_set_pos_(pm.root, x, y);
    lv_obj_set_size_(pm.root, w, h);
    pk_box(pm.root, C_PANEL, 0, ctx == 2 ? 12 : 0);
    lv_obj_clear_flag_(pm.root, F_SCROLL);
    lv_obj_add_event_cb_(pm.root, pm_ev, EV_DELETE, (void *)(uintptr_t)PM_KILL);
    pm.cont = cont;
    if (ctx == 1)
        pm.opage = (int)HW(PM_MPAGE);
    pm.cont_scroll = cont && (HW((uintptr_t)cont + 0x1c) & F_SCROLL);
    if (pm.cont_scroll)
        lv_obj_clear_flag_(cont, F_SCROLL);
    pm.ctx = ctx;
    pm.w = w;
    pm.h = h;
    pm.tab = tab;
    pm.view = pm.del_arm = 0;
    pm.err[0] = 0;
    pm_render();
}

/* a free name: base + " 2", " 3", ... (base cut so that it fits) */
static int pm_free_name(int kind, const char *base, char *out, size_t len)
{
    for (int k = 1; k < 100; k++) {
        if (k == 1)
            snprintf(out, len, "%.28s", base);
        else
            snprintf(out, len, "%.28s %d", base, k);
        if (rp_name_ok(out) && !pm_exists(kind, out))
            return 1;
    }
    return 0;
}

static void pm_edit(const char *name)
{
    char buf[1200], cur[40];
    int D[13], L[13];
    snprintf(pm.ename, sizeof pm.ename, "%s", name);
    if (!pm_read(pm.tab, name, buf, sizeof buf)) {
        pm_msg("cannot read that profile");
        return;
    }
    if (pm.tab == 0) {
        pm_rparse(buf);
        pk_cur(cur, sizeof cur);
        pm.eact = strcmp(cur, name) == 0;
    } else {
        if (!pm_tparse(buf, D)) {
            pm_msg("that profile is incomplete: fix it on the dashboard");
            return;
        }
        pm_motion_fields(D);
        pm.eact = pm_tlive(L) && memcmp(D, L, sizeof D) == 0;
    }
    pm.view = 1;
    pm.dirty = pm.del_arm = pm.rdel_arm = 0;
    pm.err[0] = 0;
    pm_render();
}

static void pm_new(void)
{
    char name[40];
    if (!pm_free_name(pm.tab, pm.tab ? "Motion" : "Resin", name, sizeof name)) {
        pm_msg("no free name");
        return;
    }
    snprintf(pm.ename, sizeof pm.ename, "%s", name);
    if (pm.tab == 0) {
        pm.nrow = 1;
        pm.um[0] = 50;
        pm.f[4].v = 30000;
        pm.f[5].v = 2500;
        pm.wb[0] = pm.wn[0] = 0;
        pm_resin_fields(19, 19, -1, -1);
    } else {
        int D[13];
        double v[13];
        if (!pm_tlive(D)) {
            if (!sgtilt_read(v))
                memcpy(v, tp_stock, sizeof v);
            for (int i = 0; i < 13; i++)
                D[i] = (int)v[i];
        }
        pm_motion_fields(D);
    }
    if (!pm_save())
        return;
    pm_edit(name);
}

/* the stock wallpaper (window 0 widgets 0 and 4: a button with image 2041): hidden on a black button, or shown again */
static void pm_bg(void)
{
    static const unsigned wi[2] = {0, 4};
    uintptr_t a = HW(PM_WIN0), w;
    int plain = !(pm.cfg & CF_STOCKBG);
    if (!a)
        return;
    for (int k = 0; k < 2; k++) {
        lvo o, img;
        w = HW(a + 4u * wi[k]);
        if (!pk_geom(w, wi[k], 0, 0, 480, 800) || !(o = pk_obj(w)) || !(img = (lvo)(uintptr_t)HW(HW(w + 4) + 4)) ||
            HW((uintptr_t)img + 4) != (uintptr_t)o)
            continue;
        if (plain) {
            if (pm.bgo[k] != o) {
                lv_obj_set_style_(o, S_BG, 0xff000000u);
                lv_obj_set_style_(o, S_BG_OPA, 255);
                pm.bgo[k] = o;
            }
            if (!(HW((uintptr_t)img + 0x1c) & F_HIDDEN)) {
                lv_obj_add_flag_(img, F_HIDDEN);
                pm.bghid[k] = img;
            }
        } else if (pm.bghid[k] == img) {
            lv_obj_clear_flag_(img, F_HIDDEN);
            pm.bghid[k] = NULL;
        }
    }
}

/* Print mode: 0 low, 1 high speed (stock speeds), 2 custom (custom tilt speeds on) */
static int pm_mode_cur(void)
{
    int on;
    pthread_mutex_lock(&t_lock);
    on = tc_on;
    pthread_mutex_unlock(&t_lock);
    return on ? 2 : HB(PM_PMODE) ? 1 : 0;
}

static int pm_mode_next(int s, int dir) { return (s + (dir > 0 ? 1 : 2)) % 3; }

static void pm_mode_set(int s)
{
    char res[160] = "ok";
    uint8_t b = s == 1;
    if (HB(PM_PMODE) != b) {
        HB(PM_PMODE) = b;
        ((int (*)(void))(uintptr_t)PM_SAVEUI)();
    }
    if ((pm_mode_cur() == 2) != (s == 2))
        sgtilt_mode_cmd(s == 2 ? "1" : "0", res, sizeof res);
    if (strncmp(res, "error", 5) == 0)
        pm_msg(res);
    pm.mshown = -1;                                   /* the app showed its own byte: show ours */
}

static void pm_mode_text(void)
{
    char t[2][40], b[112];
    if (!pm.mplab)
        return;
    pk_cur(t[0], sizeof t[0]);
    pm_mname(t[1], sizeof t[1]);
    snprintf(b, sizeof b, "Resin: %s    Motion: %s", t[0][0] ? t[0] : "none", t[1]);
    lv_label_set_text_(pm.mplab, b);
}

static void pm_mode_show(void)
{
    static const char *const img[3] = {"/customer/resources/image/2479.png", "/customer/resources/image/2478.png",
                                       "/customer/resources/image/2596.png"};
    int s;
    if (!pm.mimg || !pm.mlab)
        return;
    s = pm_mode_cur();
    if (s == pm.mshown) {
        if (s == 2 && !(++pm.tick & 63))
            pm_mode_text();
        return;
    }
    pm.mshown = s;
    lv_img_set_src_(pm.mimg, img[s]);
    lv_label_set_text_(pm.mlab, s == 2 ? "Custom" : ((const char *(*)(int))(uintptr_t)PM_TRTEXT)(s ? 0x15c : 0x15d));
    if (pm.mpbtn) {
        if (s == 2)
            lv_obj_clear_flag_(pm.mpbtn, F_HIDDEN);
        else
            lv_obj_add_flag_(pm.mpbtn, F_HIDDEN);
    }
    pm_mode_text();
}

/* the Print mode page: our arrow callbacks, the profiles button, the state shown */
static void pm_mode(void)
{
    uintptr_t arr;
    lvo box, a2, a3, w1, img, lab, par, l;
    if (pm.mgone) {                                   /* the Print mode page was left */
        pm.mgone = 0;
        if (pm.mpbtn) {
            lvo b = pm.mpbtn;
            pm.mpbtn = pm.mplab = NULL;
            lv_obj_del_(b);
        }
        if (pm.root && pm.ctx == 4)
            pm_close();
    }
    if (HW(PM_PAGE) != PM_MODEPAGE || (pm.cfg & CF_NOMODE) || !PM_TILT_OK() || !(arr = HW(PM_WIDGETS)))
        return;
    if (!pk_geom(HW(arr), 0, 16, 125, 448, 300) || !pk_geom(HW(arr + 4), 1, 85, 185, 280, 100) ||
        !pk_geom(HW(arr + 8), 2, 12, 185, 100, 100) || !pk_geom(HW(arr + 12), 3, 336, 185, 100, 100) || !(box = pk_obj(HW(arr))))
        return;
    if (box != pm.mbox) {
        a2 = pk_obj(HW(arr + 8));
        a3 = pk_obj(HW(arr + 12));
        w1 = pk_obj(HW(arr + 4));
        img = (lvo)(uintptr_t)HW(HW(HW(arr) + 4) + 4);
        lab = (lvo)(uintptr_t)HW(HW(HW(arr + 4) + 4) + 8);
        par = (lvo)(uintptr_t)HW((uintptr_t)box + 4);
        if (!a2 || !a3 || !w1 || !img || !lab || !par || HW((uintptr_t)img + 4) != (uintptr_t)box ||
            HW((uintptr_t)lab + 4) != (uintptr_t)w1)
            return;
        pm.mbox = box;
        pm.mimg = img;
        pm.mlab = lab;
        pm.mshown = -1;
        lv_obj_add_event_cb_(a2, pm_ev, EV_CLICKED, (void *)(uintptr_t)PM_MLEFT);
        lv_obj_add_event_cb_(a3, pm_ev, EV_CLICKED, (void *)(uintptr_t)PM_MRIGHT);
        lv_obj_add_event_cb_(box, pm_ev, EV_DELETE, (void *)(uintptr_t)PM_MKILL);
        if ((pm.mpbtn = lv_btn_create_(par))) {
            int c[5], b[5];
            pk_where(par, c);
            pk_where(box, b);
            lv_obj_set_pos_(pm.mpbtn, b[0] - c[0], b[3] - c[1] + 25);
            lv_obj_set_size_(pm.mpbtn, 448, 104);
            pk_box(pm.mpbtn, C_BOX, C_SELLINE, 16);
            lv_obj_set_style_(pm.mpbtn, S_BORDER_W, 2);
            lv_obj_add_flag_(pm.mpbtn, F_HIDDEN);
            lv_obj_add_event_cb_(pm.mpbtn, pm_ev, EV_CLICKED, (void *)(uintptr_t)PM_MPROF);
            lv_obj_add_event_cb_(pm.mpbtn, pm_ev, EV_DELETE, (void *)(uintptr_t)PM_MBKILL);
            if ((l = pk_label(pm.mpbtn, 0x1a, C_WHITE, 0, "Resin & motion profiles  >")))
                lv_obj_set_pos_(l, 20, 16);
            if ((pm.mplab = pk_label(pm.mpbtn, 0x16, C_SELLINE, 0, "")))
                lv_obj_set_pos_(pm.mplab, 20, 60);
        }
    }
    pm_mode_show();
}

/* the app's Print mode page handler, then ours: on the page's enter event (0x2e: the app sets its icon and name) we set the
   Custom icon / name and add our button in the same UI tick, before LVGL draws the page */
static void pm_h34(void *w, void *wd, void *e)
{
    ((void (*)(void *, void *, void *))(uintptr_t)PM_H34)(w, wd, e);
    if (e && (HW((uintptr_t)e + 8) & 0xffu) == 0x2eu)
        pm_mode();
}

static void pm_h34_install(void)
{
    uintptr_t tb = HW(PM_HTAB);
    if (pm.h34 || !tb || (tb & 3) || (tb >= 0x10000u && tb < 0x2df000u))   /* not in the binary's read-only part */
        return;
    if (HW(tb + 4u * PM_MODEPAGE) == PM_H34)
        HW(tb + 4u * PM_MODEPAGE) = (uint32_t)(uintptr_t)pm_h34;
    pm.h34 = HW(tb + 4u * PM_MODEPAGE) == (uint32_t)(uintptr_t)pm_h34 ? 1 : -1;
}

/* a clear button over the header's back arrow while a menu of ours is open */
static void pm_backcatch(void)
{
    uintptr_t a, w;
    lvo o9, par;
    int c[5], p[5];
    if (!pm.root) {
        if (pm.bcatch) {
            lvo b = pm.bcatch;
            pm.bcatch = NULL;
            lv_obj_del_(b);
        }
        return;
    }
    if (pm.bcatch || !(a = HW(PM_WIN0)))
        return;
    w = HW(a + 4u * 9);
    if (!pk_geom(w, 9, 0, 0, 100, 100) || !(o9 = pk_obj(w)) || !(par = (lvo)(uintptr_t)HW((uintptr_t)o9 + 4)))
        return;
    if (!(pm.bcatch = lv_btn_create_(par)))
        return;
    pk_where(o9, c);
    pk_where(par, p);
    lv_obj_set_pos_(pm.bcatch, c[0] - p[0], c[1] - p[1]);
    lv_obj_set_size_(pm.bcatch, 100, 100);
    pk_box(pm.bcatch, C_PANEL, 0, 0);
    lv_obj_set_style_(pm.bcatch, S_BG_OPA, 0);
    lv_obj_add_event_cb_(pm.bcatch, pm_ev, EV_CLICKED, (void *)(uintptr_t)PM_HBACK);
    lv_obj_add_event_cb_(pm.bcatch, pm_ev, EV_DELETE, (void *)(uintptr_t)PM_BKILL);
}

static void pm_do(int u)
{
    char nm[40], path[200];
    if (u != PM_DEL && pm.del_arm) {
        pm.del_arm = 0;
        if (pm.view)
            pm_render();
    }

    if (u == PM_CLOSE) {
        pm_close();
    } else if (u == PM_TAB0 || u == PM_TAB1) {
        pm.tab = u - PM_TAB0;
        pm.view = 0;
        pm.err[0] = 0;
        pm_render();
    } else if (u >= PM_NAME && u <= PM_NAME + PM_MAX && !pm.view) {
        int i = u - PM_NAME, ok;
        char buf[1024];
        int D[13];
        if (i < pm.n || i == PM_MAX) {
            if (pm.tab == 0)
                ok = pm_use_resin(i < pm.n ? pm.names[i] : "off");
            else if (i == PM_MAX)
                ok = pm_use_motion(NULL);
            else if (!pm_read(1, pm.names[i], buf, sizeof buf) || !pm_tparse(buf, D))
                ok = 0, pm_msg("that profile is incomplete: fix it on the dashboard");
            else
                ok = pm_use_motion(D);
            if (ok)
                pm.err[0] = 0;
            pm_render();
        }
    } else if (u >= PM_EDIT && u < PM_EDIT + PM_MAX && !pm.view) {
        if (u - PM_EDIT < pm.n) {
            snprintf(nm, sizeof nm, "%s", pm.names[u - PM_EDIT]);
            pm_edit(nm);
        }
    } else if (u == PM_NEW && !pm.view) {
        pm_new();
    } else if (u >= PM_STEP && u < PM_STEP + 2 * PM_FMAX && pm.view) {
        pm_step((u - PM_STEP) / 2, (u - PM_STEP) & 1 ? 1 : -1);
    } else if (u == PM_BACK && pm.view) {
        pm.view = 0;
        pm.err[0] = 0;
        pm_render();
    } else if (u == PM_SAVE && pm.view) {
        if (pm_save()) {
            int D[13];
            pm.err[0] = 0;
            if (pm.eact && pm.tab == 0)               /* in use: the printer takes the new values */
                pm_use_resin(pm.ename);
            else if (pm.eact) {
                pm_mvals(D);
                pm_use_motion(D);
            }
            pm_render();
        }
    } else if (u == PM_USE && pm.view) {
        int D[13];
        if ((!pm.dirty || pm_save()) && (pm.tab == 0 ? pm_use_resin(pm.ename) : (pm_mvals(D), pm_use_motion(D)))) {
            pm.eact = 1;
            pm.err[0] = 0;
        }
        pm_render();
    } else if (u == PM_DUP && pm.view) {
        char was[40];
        snprintf(was, sizeof was, "%s", pm.ename);
        if (!pm_free_name(pm.tab, was, nm, sizeof nm)) {
            pm_msg("no free name");
            return;
        }
        snprintf(pm.ename, sizeof pm.ename, "%s", nm);
        if (!pm_save()) {
            snprintf(pm.ename, sizeof pm.ename, "%s", was);
            return;
        }
        pm.eact = 0;
        pm.err[0] = 0;
        pm_render();
    } else if (u == PM_DEL && pm.view) {
        if (!pm.del_arm) {
            pm.del_arm = 1;
            pm_render();
            return;
        }
        pm.del_arm = 0;
        snprintf(path, sizeof path, "%s/%s/%s.txt", sg_csvdir, pm_dir(pm.tab), pm.ename);
        if (unlink(path) != 0) {
            pm_msg("deleting failed");
            return;
        }
        if (pm.tab == 0 && pm.eact)
            pm_use_resin("off");
        pm.view = 0;
        pm.err[0] = 0;
        pm_render();
    } else if (u >= PM_UM && u < PM_UM + 2 * PM_RROWS && pm.view && pm.tab == 0) {
        pm_umstep((u - PM_UM) / 2, (u - PM_UM) & 1 ? 1 : -1);
    } else if (u >= PM_RDEL && u < PM_RDEL + PM_RROWS && pm.view && pm.tab == 0) {
        int r = u - PM_RDEL;
        if (pm.rdel_arm != r + 1) {
            pm.rdel_arm = r + 1;
        } else {
            pm.rdel_arm = 0;
            pm_rdel(r);
        }
        pm_render();
    } else if (u == PM_RADD && pm.view && pm.tab == 0) {
        if (!pm_radd())
            pm_msg("no more layer heights");
        pm_render();
    } else if (u == PM_HBACK && pm.root) {             /* the header's back arrow: one step back in our menu */
        if (pm.view) {
            pm.view = pm.del_arm = 0;
            pm.err[0] = 0;
            pm_render();
        } else {
            pm_close();
        }
    } else if (u >= PM_CFG && u < PM_CFG + PM_NCFG && pm.root && pm.tab == 2) {
        int i = u - PM_CFG;
        if (!pm_cfg_set(i, !(pm.cfg & 1 << i)))
            pm_msg("cannot write /customer/mod");
        else
            pm.err[0] = 0;
        if (i == 0)
            pm_bg();
        pm_render();
    } else if ((u == PM_MLEFT || u == PM_MRIGHT) && pm.mbox && HW(PM_PAGE) == PM_MODEPAGE && pm.mshown >= 0) {
        pm_mode_set(pm_mode_next(pm.mshown, u == PM_MRIGHT ? 1 : -1));
    } else if (u == PM_MPROF && pm.mbox && HW(PM_PAGE) == PM_MODEPAGE) {
        lvo par = (lvo)(uintptr_t)HW((uintptr_t)pm.mbox + 4);
        int c[5];
        if (par) {
            pk_where(par, c);
            pm_open(par, -c[0], 100 - c[1], 480, 700, 1, 4, NULL);
        }
    } else if ((u == PM_TILE0 || u == PM_TILE1 || u == PM_TILE2) && pm.tcont) {
        uintptr_t arr = HW(PM_WIDGETS);
        lvo o44 = arr ? pk_obj(HW(arr + 4u * 44)) : NULL;
        int c[5], dx = (int)(int16_t)HW(PM_RELEASE) - (int)(int16_t)HW(PM_PRESS);
        if (!o44 || dx > 20 || dx < -20)              /* a swipe, not a tap (the app's own test) */
            return;
        pk_where(o44, c);                             /* the overlay covers the visible page: x 0 y 100 on the screen; */
        pm_open(pm.tcont, 480 - c[0], 125 - c[1], 480, 700, u - PM_TILE0, 1, pm.tcont);   /* widget 44 sits at 480,25 in it */
    } else if (u == PM_PRINT && pm.pbtn && HW(PM_PAGE) == PM_PRPAGE) {
        uintptr_t arr = HW(PM_WIDGETS);
        lvo o0 = arr ? pk_obj(HW(arr)) : NULL;
        if (o0)
            pm_open(o0, 0, 72, 480, 728, 0, 3, NULL);
    }
}

/* ---- Settings tiles ---- */
static void pm_tile_text(void)
{
    char t[3][40];
    pk_cur(t[0], sizeof t[0]);
    if (!t[0][0])
        snprintf(t[0], sizeof t[0], "none");
    pm_mname(t[1], sizeof t[1]);
    pm_version(t[2], sizeof t[2]);
    for (int k = 0; k < 3; k++)
        if (pm.tname[k] && strcmp(t[k], pm.tshown[k]) != 0) {
            snprintf(pm.tshown[k], sizeof pm.tshown[k], "%s", t[k]);
            lv_label_set_text_(pm.tname[k], t[k]);
        }
}

static int pm_settings_check(lvo *cp)
{
    uintptr_t arr;
    lvo cont, o44, o33, o20;
    int a[5], c[5];
    uintptr_t spec;
    unsigned cnt;
    if (HW(PM_PAGE) != PM_SETPAGE || !(arr = HW(PM_WIDGETS)))
        return 1;
    if (!pk_geom(HW(arr + 12), 3, 0, 100, 480, 700) || !(cont = pk_obj(HW(arr + 12))))
        return 2;
    *cp = cont;
    if (pm.tpage && pm.tcont == cont)
        return 0;
    if (HW((uintptr_t)cont + 0x1c) & F_HIDDEN)        /* not on the screen: LVGL has not placed the tiles */
        return 3;
    if (HW(PM_MENU) != 3u || HW(PM_MLAST) != 1u)
        return 6;
    if (!pk_geom(HW(arr + 4u * 44), 44, 480, 25, 214, 300) || !pk_geom(HW(arr + 4u * 33), 33, 480, 345, 214, 300) ||
        !pk_geom(HW(arr + 4u * 20), 20, 714, 25, 214, 300) || !(o44 = pk_obj(HW(arr + 4u * 44))) ||
        !(o33 = pk_obj(HW(arr + 4u * 33))) || !(o20 = pk_obj(HW(arr + 4u * 20))) ||
        HW((uintptr_t)o44 + 4) != (uintptr_t)cont || HW((uintptr_t)o33 + 4) != (uintptr_t)cont ||
        HW((uintptr_t)o20 + 4) != (uintptr_t)cont)
        return 4;
    pk_where(o44, a);
    pk_where(o33, c);
    if (c[0] != a[0] || c[1] - a[1] != 320)
        return 4;
    pk_where(o20, c);
    if (c[0] - a[0] != 234 || c[1] != a[1])
        return 4;
    spec = HW((uintptr_t)cont + 8);                   /* LVGL spec_attr {children, child_cnt}: nothing shown where our tiles go */
    cnt = spec ? HW(spec + 4) : 0;
    pm.cslot = 1;
    for (unsigned i = 0; spec && i < cnt && i < 96; i++) {
        lvo ch = (lvo)(uintptr_t)HW(HW(spec) + 4u * i);
        int x1, y1, x2, y2;
        if (!ch || (HW((uintptr_t)ch + 0x1c) & F_HIDDEN))
            continue;
        pk_where(ch, c);
        x1 = c[0] - a[0] + 480;
        y1 = c[1] - a[1] + 25;
        x2 = c[2] - a[0] + 480;
        y2 = c[3] - a[1] + 25;
        if (x2 <= x1 || y2 <= y1)
            continue;
        if (x1 < 944 + 448 && x2 >= 944 && y1 < 25 + 620 && y2 >= 25) {
            pm.blk[0] = x1, pm.blk[1] = y1, pm.blk[2] = x2, pm.blk[3] = y2;
            return 5;
        }
        if (x1 < 714 + 214 && x2 >= 714 && y1 < 345 + 300 && y2 >= 345 && !(x1 == 710 && y1 == 125 && y2 < 400)) {
            pm.blk[0] = x1, pm.blk[1] = y1, pm.blk[2] = x2, pm.blk[3] = y2;
            pm.cslot = 0;                             /* the app's empty object 710,125 234 x 234 does not count */
        }
    }
    return 0;
}

/* Settings shown with our page: its last page is 2 (the app sets 1 each time Settings opens); a style write redraws the dots */
/* Settings with our page: its last page is 2 (the app sets 1 each time Settings opens), 0 while a menu of ours is open
   (no dots; the page it was opened on stays); a style write redraws the dots */
static void pm_dots(void)
{
    lvo cont = pm.tcont;
    uint32_t want, cur;
    if (!cont || HW(PM_PAGE) != PM_SETPAGE || HW(PM_MENU) != 3u || (HW((uintptr_t)cont + 0x1c) & F_HIDDEN))
        return;
    want = pm.root && pm.ctx == 1 ? 0u : 2u;
    if (want == 0 && HW(PM_MPAGE) != (uint32_t)pm.opage)
        HW(PM_MPAGE) = (uint32_t)pm.opage;
    cur = HW(PM_MLAST);
    if (cur <= 2u && cur != want) {
        HW(PM_MLAST) = want;
        lv_obj_set_style_(cont, S_PAD_R, 0);          /* the page creation set 0 already */
    }
}

static void pm_settings(void)
{
    static const char *const tt[3] = {"Resin profiles", "Motion profiles", "CFW settings"};
    static const char *const img[3] = {"/customer/resources/image/2159.png", "/customer/resources/image/2596.png",
                                       "/customer/resources/image/2911.png"};
    static const int isz[3] = {80, 140, 140};
    lvo cont = NULL;
    if (!pm.off)
        pm.off = access("/customer/mod/sgprof_disable", F_OK) == 0 ? -1 : 1;
    if (pm.off < 0)
        return;
    pm.why = pm_settings_check(&cont);
    if (pm.root && pm.ctx == 1 && (pm.why == 1 || pm.why == 2 || pm.cont != cont || (HW((uintptr_t)cont + 0x1c) & F_HIDDEN)))
        pm_close();                                   /* Settings left (back to the home menu) */
    if (pm.why)
        return;
    if (pm.tpage && pm.tcont == cont) {
        pm_dots();
        if (!(++pm.tick & 127) && !(HW((uintptr_t)cont + 0x1c) & F_HIDDEN))
            pm_tile_text();
        return;
    }
    if (!(pm.tpage = lv_obj_create_(cont)))
        return;
    pm.tcont = cont;
    lv_obj_set_pos_(pm.tpage, 928, 0);                /* page 3: 2 x 464 */
    lv_obj_set_size_(pm.tpage, 480, 700);
    pk_box(pm.tpage, C_PANEL, 0, 0);
    lv_obj_set_style_(pm.tpage, S_BG_OPA, 0);
    lv_obj_clear_flag_(pm.tpage, F_SCROLL);
    lv_obj_add_flag_(pm.tpage, F_BUBBLE);
    lv_obj_add_event_cb_(pm.tpage, pm_ev, EV_DELETE, (void *)(uintptr_t)PM_TKILL);
    pm.tshown[0][0] = pm.tshown[1][0] = pm.tshown[2][0] = 0;
    for (int k = 0; k < 3; k++) {
        lvo b = lv_btn_create_(k < 2 || !pm.cslot ? pm.tpage : cont), l;
        if (!b)
            return;
        pm.tile[k] = b;
        if (k < 2)
            lv_obj_set_pos_(b, 16 + 234 * k, 25);
        else if (pm.cslot)
            lv_obj_set_pos_(b, 714, 345);             /* page 2's free slot */
        else
            lv_obj_set_pos_(b, 16, 345);
        lv_obj_set_size_(b, 214, 300);
        pk_box(b, C_TILE, C_TILELINE, 16);
        lv_obj_set_style_(b, S_BG_OPA, C_TILEOPA);
        lv_obj_add_flag_(b, F_BUBBLE);
        lv_obj_add_event_cb_(b, pm_ev, EV_CLICKED, (void *)(uintptr_t)(PM_TILE0 + k));
        if (k == 2)
            lv_obj_add_event_cb_(b, pm_ev, EV_DELETE, (void *)(uintptr_t)PM_CKILL);
        if ((l = lv_img_create_(b))) {
            lv_img_set_src_(l, img[k]);
            lv_obj_set_pos_(l, (214 - isz[k]) / 2, 40 + (140 - isz[k]) / 2);
        }
        if ((l = pk_label(b, 0x1a, C_WHITE, 1, tt[k])))
            lv_obj_set_pos_(l, 0, 62);
        if ((pm.tname[k] = pk_label(b, 0x16, C_SELLINE, 1, "")))
            lv_obj_set_pos_(pm.tname[k], 0, 100);
    }
    pm_tile_text();
    pm_dots();
    pm.tiles_n++;
}

/* the print page: a Profiles button on the preview's top right (left of widget 37 when that one is shown) */
static void pm_print(void)
{
    uintptr_t arr;
    lvo o0, o37;
    int x;
    if (pm.cfg & CF_NOPRBTN) {
        if (pm.pbtn) {
            lvo b = pm.pbtn;
            pm.pbtn = NULL;
            lv_obj_del_(b);
        }
        return;
    }
    if (pm.pbtn || HW(PM_PAGE) != PM_PRPAGE || !(arr = HW(PM_WIDGETS)))
        return;
    if (!pk_geom(HW(arr), 0, 0, 0, 480, 800) || !pk_geom(HW(arr + 4), 1, 16, 709, 448, 80) ||
        !pk_geom(HW(arr + 24), 6, 32, 92, 416, 312) || !(o0 = pk_obj(HW(arr))))
        return;
    o37 = pk_geom(HW(arr + 4u * 37), 37, 335, 14, 77, 36) ? pk_obj(HW(arr + 4u * 37)) : NULL;
    x = o37 && !(HW((uintptr_t)o37 + 0x1c) & F_HIDDEN) ? 236 : 316;
    if (!(pm.pbtn = lv_btn_create_(o0)))
        return;
    lv_obj_set_pos_(pm.pbtn, x, 104);
    lv_obj_set_size_(pm.pbtn, 120, 48);
    pk_box(pm.pbtn, C_BOX, C_SELLINE, 10);
    lv_obj_set_style_(pm.pbtn, S_BORDER_W, 2);
    lv_obj_add_event_cb_(pm.pbtn, pm_ev, EV_CLICKED, (void *)(uintptr_t)PM_PRINT);
    lv_obj_add_event_cb_(pm.pbtn, pm_ev, EV_DELETE, (void *)(uintptr_t)PM_PKILL);
    pk_label(pm.pbtn, 0x18, C_WHITE, 1, "Profiles");
    pm.pbtn_n++;
}

/* UI thread, every UI loop tick (sgpick_tick) */
/* UI thread, every UI loop tick (sgpick_tick) */
static void pm_tick(void)
{
    static unsigned n;
    if (!pm.cfg_read)
        pm_cfg_load();
    if (!(n++ & 63))
        pm_bg();
    pm_settings();
    pm_print();
    while (pm.qh != pm.qt) {
        int u = pm.q[pm.qh++ & 15];
        pm_do(u);
    }
    if (!pm.h34 && !(pm.cfg & CF_NOMODE) && PM_TILT_OK())
        pm_h34_install();
    pm_mode();
    pm_backcatch();
    pm_dots();
}
