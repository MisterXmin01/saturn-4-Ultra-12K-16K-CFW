/*
 * sgpeel.c - Vision + Force Smart Peel (dynamic tilt angle) pure logic.
 *
 * #included by sgtap.c before sgtilt.c (which executes the fq6630 hardware stop and updates
 * chitu's axis->cur_steps for symmetric return), and unit-tested standalone on host (sgpeeltest.c).
 *
 * Zero libm dependency (uses tiny pure-C sqrt / acos helpers).
 *
 * How it works on every release move (0..140 deg eccentric crank rotation):
 *   1. Feed-forward geometry gate from sglayer.c (verified orientation on both 12K and 16K:
 *      row 0 = front dropping edge, row MAX = rear vat hinge):
 *        - ymax_frac in [0, 1] = rear-most lit row (closest to the vat hinge, peels LAST).
 *        - area_cm2 = lit cross-section area of the cured layer.
 *        - Computes theta_geom via eccentric crank cosine law (1 - cos(theta)) / (1 - cos(140 deg))
 *          scaled by hinge lever arm (1 - 0.68 * ymax_frac) and user-tunable geom_pct (50..150%).
 *        - Three modes (vis_mode): 0 = Off, 1 = Multi-part only (zones >= 2 or no image), 2 = Always.
 *        - When active for the layer, never allows stopping before max(cfg.min_deg, theta_geom),
 *          preventing multi-part false stops when a front part peels before a rear hinge-side part.
 *   2. Force-stability feedback (Dynamic Wait style, immune to buoyancy offset and thermal drift):
 *        - Maintains sliding window of the last cfg.win_deg degrees of tilt (default 12 deg).
 *        - Computes least-squares slope (g/deg) and peak-to-peak spread (max - min) in the window.
 *        - Requires:
 *            a) At least SP_MIN_PTS (3) samples spanning >= 0.6 * win_deg,
 *            b) |slope * win_deg| <= cfg.grad_g (default 6 g over 12 deg),
 *            c) (w_max - w_min) <= cfg.band_g (default 12 g over 12 deg) -> blocks peak crests,
 *            d) Active-pull guard: if layer_min_g < -60 g, window mean must have rebounded at least
 *               40% of the peak magnitude from layer_min_g -> blocks wide suction plateaus.
 *   3. Base / transition layers (1-based layer <= cfg.base_layers):
 *        - Enforces floor of cfg.base_deg (default 110 deg) so bottom layers always peel cleanly.
 */
#ifndef SGPEEL_C
#define SGPEEL_C

#include <stdint.h>
#include <string.h>

#define SP_MAX_PTS   256
#define SP_MIN_PTS   3
#define SP_MAX_DEG   140.0
#define SP_CRANK_140 1.766044443118978 /* 1 - cos(140 deg) */
#define SP_DL_PEAKMIN 100.0            /* upstream sgdl.c: g, smaller = no peel */
#define SP_DL_RISE    2.0              /* upstream sgdl.c: g rise per sample after peak */
#ifdef SGTAP_12K
#define SP_DL_NRISE   4                /* 12K CS1237 40 Hz: 4 rising readings = ~100 ms */
#else
#define SP_DL_NRISE   2                /* 16K UART 5 Hz: 2 rising readings = ~400 ms */
#endif
#define SP_DL_NOPEEL  20.0             /* upstream sgdl.c: deg with < 100 g = no peel */

struct sp_cfg {
    int on;            /* 0 = OFF (default, observe-only), 1 = active dynamic tilt angle */
    int min_deg;       /* hard minimum tilt angle for normal layers (40..130, default 50) */
    int base_deg;      /* minimum tilt angle for base/transition layers (60..140, default 110) */
    int base_layers;   /* 1-based layer count treated as base/transition (0..50, default 10) */
    double win_deg;    /* sliding follow-through window in degrees (6..30, default 12.0) */
    double grad_g;     /* max |slope * win_deg| in grams (1..30, default 6.0) */
    double band_g;     /* max (max - min) in window in grams (3..60, default 12.0) */
    int vis_mode;      /* 0 = off, 1 = multi-part only (zones >= 2), 2 = always */
    int geom_pct;      /* geometry gate scale in % (50..150, default 100) */
};

struct sp_geom {
    int valid;         /* 1 = decoded layer image available */
    double cm2;        /* lit area cm^2 */
    double ymin;       /* front-most lit row [0..1] */
    double ymax;       /* rear-most lit row [0..1] (closest to vat hinge) */
    int zones;         /* distinct front-to-back object bands */
};

struct sp_pt {
    double deg;
    double g;
};

struct sp_det {
    double base_raw, k;
    double gate_deg;           /* hard minimum angle before stop is allowed */
    double geom_deg;           /* geometry-computed minimum angle (for telemetry & vfast gate) */
    double vfast_gate;         /* minimum angle before Dynamic Lift vfast speedup is allowed */
    double layer_min_g;        /* most negative force seen so far on this release */
    double prev_g;             /* previous sample (g) for upstream peak-recovery detection */
    int rising;                /* consecutive rising readings (> SP_DL_RISE g) after peak */
    int peak_sep;              /* 1 = upstream peak-recovery seen (-min >= 100 g + 2 rising) */
    int nopeel;                /* 1 = upstream no-peel seen (deg >= 20 & -min < 100 g) */
    int vfast_fired;           /* 1 = unified detector approved Dynamic Lift vfast speedup */
    double vfast_deg;          /* angle at which vfast speedup fired */
    double last_slope_g;       /* |slope * win_deg| at last check */
    double last_band_g;        /* (max - min) at last check */
    int triggered;             /* 1 = Dynamic Tilt early-stop condition met */
    double trig_deg;           /* angle at which stop triggered */
    int head, count;
    struct sp_pt pts[SP_MAX_PTS];
};

static double sp_sqrt(double x)
{
    double r;
    if (x <= 0.0)
        return 0.0;
    r = x > 1.0 ? x * 0.5 : 1.0;
    for (int i = 0; i < 16; i++)
        r = 0.5 * (r + x / r);
    return r;
}

/* Pure-C acos(x) in degrees, accurate to < 0.05 deg across [-1, 1] (Abramowitz & Stegun 4.4.45) */
static double sp_acos_deg(double x)
{
    int neg = 0;
    double ret;
    if (x <= -1.0) return 180.0;
    if (x >= 1.0) return 0.0;
    if (x < 0.0) {
        neg = 1;
        x = -x;
    }
    ret = -0.0187293;
    ret = ret * x + 0.0742610;
    ret = ret * x - 0.2121144;
    ret = ret * x + 1.5707288;
    ret = ret * sp_sqrt(1.0 - x);
    ret = ret * (180.0 / 3.14159265358979323846);
    return neg ? 180.0 - ret : ret;
}

static void sp_cfg_defaults(struct sp_cfg *c)
{
    c->on = 0;
    c->min_deg = 40;
    c->base_deg = 110;
    c->base_layers = 30;
    c->win_deg = 12.0;
    c->grad_g = 6.0;
    c->band_g = 12.0;
    c->vis_mode = 0;
    c->geom_pct = 100;
}

static void sp_cfg_clamp(struct sp_cfg *c)
{
    c->on = c->on ? 1 : 0;
    if (c->min_deg < 40) c->min_deg = 40;
    if (c->min_deg > 130) c->min_deg = 130;
    if (c->base_deg < 60) c->base_deg = 60;
    if (c->base_deg > 140) c->base_deg = 140;
    if (c->base_deg < c->min_deg) c->base_deg = c->min_deg;
    if (c->base_layers < 0) c->base_layers = 0;
    if (c->base_layers > 50) c->base_layers = 50;
    if (c->win_deg < 6.0) c->win_deg = 6.0;
    if (c->win_deg > 30.0) c->win_deg = 30.0;
    if (c->grad_g < 1.0) c->grad_g = 1.0;
    if (c->grad_g > 30.0) c->grad_g = 30.0;
    if (c->band_g < 3.0) c->band_g = 3.0;
    if (c->band_g > 60.0) c->band_g = 60.0;
    if (c->band_g < c->grad_g) c->band_g = c->grad_g;
    if (c->vis_mode < 0) c->vis_mode = 0;
    if (c->vis_mode > 2) c->vis_mode = 2;
    if (c->geom_pct < 50) c->geom_pct = 50;
    if (c->geom_pct > 150) c->geom_pct = 150;
}

/* Geometry-based minimum crank angle (deg) from layer image (hinge at ymax = 1.0) */
static double sp_geom_angle(const struct sp_geom *gm, int geom_pct)
{
    double ymax, cm2, lever, d_part, d_need, c, scale;
    if (!gm || !gm->valid)
        return 128.0;                  /* conservative fallback when no layer image is available */
    if (gm->cm2 <= 0.001)
        return 45.0;                   /* blank layer */
    ymax = gm->ymax;
    if (ymax < 0.0) ymax = 0.0;
    if (ymax > 1.0) ymax = 1.0;
    cm2 = gm->cm2 < 0.0 ? 0.0 : gm->cm2;
    scale = (geom_pct >= 50 && geom_pct <= 150) ? (double)geom_pct / 100.0 : 1.0;
    lever = 1.0 - 0.68 * ymax;         /* 1.00 at front dropping edge -> 0.32 at rear hinge */
    {
        double area_f = sp_sqrt(cm2 / 60.0);
        if (area_f > 1.0) area_f = 1.0;
        d_part = (0.08 + 0.18 * area_f) * scale; /* calibrated peel clearance + FEP tenting */
    }
    d_need = d_part / lever;
    if (d_need >= 0.96)
        return 128.0;
    c = 1.0 - SP_CRANK_140 * d_need;
    return sp_acos_deg(c);
}

static int sp_vis_active(const struct sp_cfg *cfg, const struct sp_geom *gm)
{
    if (cfg->vis_mode == 2)
        return 1;
    if (cfg->vis_mode == 1)
        return (!gm || !gm->valid || gm->zones >= 2) ? 1 : 0;
    return 0;
}

static void sp_det_start(struct sp_det *d, const struct sp_cfg *cfg,
                         const struct sp_geom *gm, int layer1,
                         double base_raw, double k)
{
    double gate, gdeg;
    int vact;
    memset(d, 0, sizeof *d);
    d->base_raw = base_raw;
    d->k = k > 0.0 ? k : 100.33;
    gdeg = sp_geom_angle(gm, cfg->geom_pct);
    vact = sp_vis_active(cfg, gm);
    d->geom_deg = gdeg;
    d->vfast_gate = vact ? gdeg : 0.0;
    gate = (double)cfg->min_deg;
    if (vact && gdeg > gate)
        gate = gdeg;
    if (layer1 <= cfg->base_layers && (double)cfg->base_deg > gate)
        gate = (double)cfg->base_deg;
    if (gate > SP_MAX_DEG - 4.0)
        gate = SP_MAX_DEG - 4.0;
    d->gate_deg = gate;
}

/* Feed one gauge sample (raw, deg):
 * Returns bitmask:
 *   bit 0 (1) = Dynamic Tilt early-stop condition met (once per release)
 *   bit 1 (2) = Dynamic Lift vfast speed-up approved (once per release, gated by vision geom_deg)
 */
static int sp_det_feed(struct sp_det *d, const struct sp_cfg *cfg, double raw, double deg)
{
    double g;
    int ev = 0;
    if (deg < 0.0)
        return 0;
    g = (raw - d->base_raw) / d->k;
    /* Upstream sgdl.c peak-recovery tracker (runs across full release for both Lift & Tilt) */
    if (d->count == 0 || g < d->layer_min_g) {
        d->layer_min_g = g;
        d->rising = 0;
    } else if (g > d->prev_g + SP_DL_RISE) {
        d->rising++;
    } else {
        d->rising = 0;
    }
    d->prev_g = g;
    if (!d->peak_sep && -d->layer_min_g >= SP_DL_PEAKMIN && d->rising >= SP_DL_NRISE)
        d->peak_sep = 1;
    if (!d->peak_sep && !d->nopeel && deg >= SP_DL_NOPEEL && -d->layer_min_g < SP_DL_PEAKMIN)
        d->nopeel = 1;

    d->pts[d->head].deg = deg;
    d->pts[d->head].g = g;
    d->head = (d->head + 1) % SP_MAX_PTS;
    if (d->count < SP_MAX_PTS)
        d->count++;

    /* Unified Dynamic Lift speed-up approval: requires upstream peak_sep/nopeel AND passing
     * the vision geometry gate (when use_vision=1) so multi-part prints don't slam into a rear part. */
    if (!d->vfast_fired && deg >= d->vfast_gate && (d->peak_sep || d->nopeel)) {
        d->vfast_fired = 1;
        d->vfast_deg = deg;
        ev |= 2;
    }

    if (d->triggered || deg < d->gate_deg || deg >= SP_MAX_DEG - 4.0)
        return ev;

    /* Evaluate sliding window [deg - win_deg, deg]; on slow ~5 Hz UART gauges (16K) where fewer
     * than SP_MIN_PTS samples fall inside win_deg, include up to SP_MIN_PTS samples (max 36 deg span)
     * so both 40 Hz (12K) and 5 Hz (16K) have a well-conditioned regression. */
    {
        double wstart = deg - cfg->win_deg;
        double min_start = deg - (cfg->win_deg > 36.0 ? cfg->win_deg : 36.0);
        double sx = 0.0, sy = 0.0, sxx = 0.0, sxy = 0.0;
        double wmin = 0.0, wmax = 0.0, dmin = deg, dmax = deg;
        int n = 0;

        for (int i = 0; i < d->count; i++) {
            int idx = (d->head - 1 - i + SP_MAX_PTS) % SP_MAX_PTS;
            double x = d->pts[idx].deg;
            double y = d->pts[idx].g;
            if (x < wstart && (n >= SP_MIN_PTS || x < min_start))
                break;
            if (n == 0) {
                wmin = wmax = y;
                dmin = dmax = x;
            } else {
                if (y < wmin) wmin = y;
                if (y > wmax) wmax = y;
                if (x < dmin) dmin = x;
                if (x > dmax) dmax = x;
            }
            sx += x;
            sy += y;
            sxx += x * x;
            sxy += x * y;
            n++;
        }

        if (n < SP_MIN_PTS || (dmax - dmin) < 0.6 * cfg->win_deg)
            return ev;

        {
            double den = (double)n * sxx - sx * sx;
            double slope = den > 1e-6 ? ((double)n * sxy - sx * sy) / den : 0.0;
            double span_w = (dmax - dmin) > cfg->win_deg ? (dmax - dmin) : cfg->win_deg;
            double d_reg = slope * span_w;
            double band = wmax - wmin;
            double mean = sy / (double)n;
            if (d_reg < 0.0) d_reg = -d_reg;
            d->last_slope_g = d_reg;
            d->last_band_g = band;

            /* Active-pull guard: do not trigger while still sitting at the bottom of a large peel peak */
            if (d->layer_min_g < -60.0) {
                double rebound = mean - d->layer_min_g;
                if (rebound < 0.40 * (-d->layer_min_g))
                    return ev;
            }

            if (d_reg <= cfg->grad_g && band <= cfg->band_g) {
                d->triggered = 1;
                d->trig_deg = deg;
                if (!d->vfast_fired) {
                    d->vfast_fired = 1;
                    d->vfast_deg = deg;
                    ev |= 2;
                }
                ev |= 1;
            }
        }
    }
    return ev;
}

#endif
