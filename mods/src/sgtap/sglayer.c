/*
 * sglayer.c - live current-layer preview & cross-section area (streaming RLE downsampler),
 * #included by sgtap.c after sgmx.c / sgnoaa.c.
 *
 * Passively taps the compressed layer stream written by chitu to /dev/spidev0.0 during printing
 * and downsamples it on-the-fly into a 320x180 8-bit grayscale thumbnail (max-pooling so thin
 * resin supports stay crisp) while counting exact lit pixels for cross-section area (cm^2 and %).
 *
 * Zero dynamic allocation (~115 KB static BSS, fork-safe), skips Multi Exposure's own swap writes
 * (mx_tid), and writes atomically to /tmp/sgweb/layer.pgm (tmpfs RAM, zero eMMC/NAND wear).
 * Kill switch: /customer/mod/sglayer_disable.
 */
#define LP_W          320u
#define LP_H          180u
#define LP_HW         (LP_W / 2u)
#define LP_BYTES      (LP_W * LP_H)
#define LP_NBAND      16u              /* front-to-hinge bands for multi-zone peel detection */

#ifdef SGTAP_12K
#define LP_SRC_W      11520u
#define LP_SRC_H      5120u
#define LP_HALF_W     5760u
#define LP_HALFROWS   10240u
#define LP_MM_W       218.88
#define LP_MM_H       122.88
#define LP_AREA_CM2   268.959744       /* 21.888 * 12.288 cm^2 */
#else
#define LP_SRC_W      15120u
#define LP_SRC_H      6230u
#define LP_HALF_W     7560u
#define LP_HALFROWS   12460u
#define LP_MM_W       211.68
#define LP_MM_H       118.37
#define LP_AREA_CM2   250.565616       /* 21.168 * 11.837 cm^2 */
#endif

static pthread_mutex_t lp_lock = PTHREAD_MUTEX_INITIALIZER;
static volatile int lp_en;             /* 1 = active (in chitu and not disabled) */
static uint8_t lp_work[LP_BYTES];      /* burst in progress */
static uint8_t lp_ready[LP_BYTES];     /* completed layer waiting for writer thread */
static int lp_inburst, lp_ok;
static unsigned lp_h, lp_px, lp_val, lp_row_off;
static unsigned lp_row_lit, lp_ymin;
static int lp_ymax;
static uint32_t lp_band_lit[LP_NBAND];
static uint64_t lp_lit, lp_last_us;
static int lp_dirty;
static double lp_ready_pct, lp_ready_cm2, lp_ready_ymin, lp_ready_ymax;
static double lp_prev_cm2, lp_prev_ymin, lp_prev_ymax;
static int lp_ready_zones, lp_prev_zones;
static unsigned lp_ready_seq;
static uint64_t lp_ready_us;

/* published to live.json only after layer.pgm rename succeeds */
static unsigned lp_pub_seq;
static double lp_pub_pct, lp_pub_cm2, lp_pub_ymin, lp_pub_ymax;
static int lp_pub_zones;

static void lp_reset_burst(void)       /* lp_lock held */
{
    memset(lp_work, 0, sizeof lp_work);
    memset(lp_band_lit, 0, sizeof lp_band_lit);
    lp_inburst = 1;
    lp_ok = 1;
    lp_h = 0;
    lp_px = 0;
    lp_val = 0;
    lp_row_off = 0;
    lp_row_lit = 0;
    lp_ymin = LP_SRC_H;
    lp_ymax = -1;
    lp_lit = 0;
}

static void lp_finish_burst(void)      /* lp_lock held */
{
    lp_inburst = 0;
    if (lp_ok && lp_h == LP_HALFROWS) {
        double tot = (double)LP_SRC_W * (double)LP_SRC_H;
        int zones = 0, inz = 0;
        for (unsigned b = 0; b < LP_NBAND; b++) {
            if (lp_band_lit[b] >= 32u) {
                if (!inz) { zones++; inz = 1; }
            } else {
                inz = 0;
            }
        }
        if (lp_ready_seq > 0) {
            lp_prev_cm2 = lp_ready_cm2;
            lp_prev_ymin = lp_ready_ymin;
            lp_prev_ymax = lp_ready_ymax;
            lp_prev_zones = lp_ready_zones;
        }
        memcpy(lp_ready, lp_work, sizeof lp_ready);
        lp_ready_pct = 100.0 * (double)lp_lit / tot;
        lp_ready_cm2 = LP_AREA_CM2 * (double)lp_lit / tot;
        if (lp_lit > 0 && lp_ymax >= 0 && lp_ymin < LP_SRC_H) {
            lp_ready_ymin = (double)lp_ymin / (double)(LP_SRC_H - 1u);
            lp_ready_ymax = (double)lp_ymax / (double)(LP_SRC_H - 1u);
        } else {
            lp_ready_ymin = 0.0;
            lp_ready_ymax = 0.0;
        }
        lp_ready_zones = zones;
        lp_ready_us = now_us();
        lp_ready_seq++;
        lp_dirty = 1;
    }
}

static void lp_decode_chunk(const uint8_t *p, size_t n) /* lp_lock held */
{
    for (size_t i = 0; i < n && lp_ok; i++) {
        uint8_t c = p[i];
        unsigned run;
        if (lp_h >= LP_HALFROWS)
            return;                    /* ignore trailing zero padding */
        if (c >= 0x80u) {
            lp_val = (unsigned)(c & 0x7fu);
            run = 1u;
        } else if (c == 0u) {
            if (lp_h == 0u && lp_px == 0u) {
                lp_val = 0u;
                run = 1u;
            } else {
                lp_ok = 0;
                return;
            }
        } else {
            run = (unsigned)c;
        }
        if (lp_px + run > LP_HALF_W) {
            lp_ok = 0;
            return;
        }
        if (lp_val) {
            unsigned x0 = (lp_px * LP_HW) / LP_HALF_W;
            unsigned x1 = ((lp_px + run - 1u) * LP_HW) / LP_HALF_W;
            uint8_t pix = (uint8_t)(lp_val >= 124u ? 255u : (lp_val << 1));
            uint8_t *dst = lp_work + lp_row_off;
            lp_lit += run;
            lp_row_lit += run;
            for (unsigned x = x0; x <= x1; x++)
                if (pix > dst[x])
                    dst[x] = pix;
        }
        lp_px += run;
        if (lp_px == LP_HALF_W) {
            lp_px = 0u;
            lp_h++;
            if ((lp_h & 1u) == 0u) {   /* full row (both halves) complete: row 0 = front, LP_SRC_H-1 = hinge */
                unsigned r = (lp_h >> 1) - 1u;
                if (lp_row_lit >= 4u) {
                    if (r < lp_ymin) lp_ymin = r;
                    if ((int)r > lp_ymax) lp_ymax = (int)r;
                    lp_band_lit[(r * LP_NBAND) / LP_SRC_H] += lp_row_lit;
                }
                lp_row_lit = 0u;
            }
            if (lp_h < LP_HALFROWS) {
                unsigned dy = ((lp_h >> 1) * LP_H) / LP_SRC_H;
                lp_row_off = dy * LP_W + (lp_h & 1u) * LP_HW;
            }
        }
    }
}

/* called from write() wrapper for /dev/spidev* writes when lp_en is set */
static void sglayer_capture(const void *buf, size_t n)
{
    const uint8_t *b = buf;
    if (!lp_en || n == 0)
        return;
#ifdef SGTAP_AA
    if (mx_tid && (pid_t)syscall(SYS_gettid) == mx_tid)
        return;                        /* never capture Multi Exposure's masked swaps */
#endif
    pthread_mutex_lock(&lp_lock);
#ifdef SGTAP_12K
    if (n >= 0x400u) {
        if (!lp_inburst)
            lp_reset_burst();
        if (lp_ok)
            lp_decode_chunk(b, n);
        lp_last_us = now_us();
    } else if (lp_inburst && n == 2 && b[0] == 0xfeu && (b[1] == 0x08u || b[1] == 0x00u || b[1] == 0xfdu)) {
        lp_finish_burst();
    }
#else
    if (n >= 0x400u && b[0] == 0x3cu) {
        if (!lp_inburst)
            lp_reset_burst();
        if (lp_ok)
            lp_decode_chunk(b + 1, n - 1);
        lp_last_us = now_us();
    } else if (lp_inburst) {
        lp_finish_burst();
    }
#endif
    pthread_mutex_unlock(&lp_lock);
}

/* writer thread, every 0.5 s */
static void sglayer_tick(void)
{
    static int init_done;
    static uint8_t snap[LP_BYTES];
    int write_now = 0;
    unsigned seq = 0;
    double pct = 0, cm2 = 0, ymin = 0, ymax = 0;
    int zones = 0;
    if (!init_done) {
        init_done = 1;
        lp_en = in_chitu && access("/customer/mod/sglayer_disable", F_OK) != 0;
    }
    if (!lp_en)
        return;
    pthread_mutex_lock(&lp_lock);
    if (lp_inburst && now_us() - lp_last_us > 100000u)
        lp_finish_burst();
    if (lp_dirty) {
        memcpy(snap, lp_ready, sizeof snap);
        seq = lp_ready_seq;
        pct = lp_ready_pct;
        cm2 = lp_ready_cm2;
        ymin = lp_ready_ymin;
        ymax = lp_ready_ymax;
        zones = lp_ready_zones;
        lp_dirty = 0;
        write_now = 1;
    }
    pthread_mutex_unlock(&lp_lock);
    if (write_now) {
        char tmp[160], dst[160], hdr[32];
        int fd, hl;
        snprintf(tmp, sizeof tmp, "%s/layer.tmp", sg_livedir);
        snprintf(dst, sizeof dst, "%s/layer.pgm", sg_livedir);
        hl = snprintf(hdr, sizeof hdr, "P5\n%u %u\n255\n", LP_W, LP_H);
        fd = real_open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (fd >= 0) {
            ssize_t w1 = real_write(fd, hdr, (size_t)hl);
            ssize_t w2 = w1 == hl ? real_write(fd, snap, sizeof snap) : -1;
            real_close(fd);
            if (w1 == hl && w2 == (ssize_t)sizeof snap && rename(tmp, dst) == 0) {
                pthread_mutex_lock(&lp_lock);
                lp_pub_seq = seq;
                lp_pub_pct = pct;
                lp_pub_cm2 = cm2;
                lp_pub_ymin = ymin;
                lp_pub_ymax = ymax;
                lp_pub_zones = zones;
                pthread_mutex_unlock(&lp_lock);
            }
        }
    }
}

/* Latest decoded layer geometry. If chitu already uploaded layer N+1 right after exposure N ended
 * (< 1.5 s before release N starts), take the conservative envelope of (prev, ready) so an island
 * ending on layer N near the hinge is never underestimated. */
static int sglayer_geom(unsigned *seq, double *cm2, double *ymin, double *ymax, int *zones)
{
    int ok = 0;
    if (!lp_en)
        return 0;
    pthread_mutex_lock(&lp_lock);
    if (lp_ready_seq > 0) {
        double c = lp_ready_cm2, yn = lp_ready_ymin, yx = lp_ready_ymax;
        int z = lp_ready_zones;
        if (lp_ready_seq > 1 && now_us() - lp_ready_us < 1500000u) {
            if (lp_prev_cm2 > c) c = lp_prev_cm2;
            if (lp_prev_ymin < yn) yn = lp_prev_ymin;
            if (lp_prev_ymax > yx) yx = lp_prev_ymax;
            if (lp_prev_zones > z) z = lp_prev_zones;
        }
        if (seq) *seq = lp_ready_seq;
        if (cm2) *cm2 = c;
        if (ymin) *ymin = yn;
        if (ymax) *ymax = yx;
        if (zones) *zones = z;
        ok = 1;
    }
    pthread_mutex_unlock(&lp_lock);
    return ok;
}

static int sglayer_json(char *buf, size_t len)
{
    unsigned seq;
    double pct, cm2, ymin, ymax;
    int zones;
    if (!lp_en)
        return 0;
    pthread_mutex_lock(&lp_lock);
    seq = lp_pub_seq;
    pct = lp_pub_pct;
    cm2 = lp_pub_cm2;
    ymin = lp_pub_ymin;
    ymax = lp_pub_ymax;
    zones = lp_pub_zones;
    pthread_mutex_unlock(&lp_lock);
    if (!seq)
        return 0;
    return snprintf(buf, len, ",\"limg\":{\"seq\":%u,\"pct\":%.2f,\"cm2\":%.2f,\"w\":%u,\"h\":%u,\"mmw\":%.1f,\"mmh\":%.1f,\"ymin\":%.3f,\"ymax\":%.3f,\"zones\":%d}",
                    seq, pct, cm2, LP_W, LP_H, LP_MM_W, LP_MM_H, ymin, ymax, zones);
}
