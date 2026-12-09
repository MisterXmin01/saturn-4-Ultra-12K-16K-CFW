/*
 * sgrp.h - resin profile interpolation (pure C, no app access; used by sgexpo.c, host test sgrptest.c).
 *
 * A profile is a set of points "layer height (um) -> bottom / normal exposure (ms) [, max wait bottom / normal (ms)]".
 * For a layer of height um:
 *   - an exact point (within 1 um) is used as it is                                  how = RP_EXACT
 *   - between two points: linear between them                                         how = RP_INTERP
 *   - outside the points: the slope of the nearest two points, limited to 0.5 .. 2 x
 *     the end point's value (one point only: that point's values)                       how = RP_EXTRAP
 * Wait (0 = keep the slicer's wait): interpolated only when both points have one, else the nearer point's value.
 * Results are limited to 0 .. maxms (exposure) and 0 .. maxwait.
 */
#ifndef SGRP_H
#define SGRP_H

#define RP_NONE   (-1)
#define RP_EXACT  0
#define RP_INTERP 1
#define RP_EXTRAP 2

struct rp_row { int um; float b, n, wb, wn; };
struct rp_val { float b, n, wb, wn; int how, near; };     /* near = index of the nearest point */

static int rp_sort(struct rp_row *r, int n)             /* by height; duplicate heights: the later line wins. Returns the new count */
{
    for (int i = 1; i < n; i++) {
        struct rp_row x = r[i];
        int j = i - 1;
        while (j >= 0 && r[j].um > x.um) {
            r[j + 1] = r[j];
            j--;
        }
        r[j + 1] = x;
    }
    for (int i = 0; i + 1 < n;)
        if (r[i].um == r[i + 1].um) {
            for (int k = i; k + 1 < n; k++)
                r[k] = r[k + 1];
            n--;
        } else {
            i++;
        }
    return n;
}

static float rp_lim(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static float rp_lerp(float a, float b, float t)
{
    return a + (b - a) * t;
}

static float rp_wait(float a, float b, float t)         /* 0 = none: only blend two real waits */
{
    if (a > 0 && b > 0)
        return rp_lerp(a, b, t);
    return t < 0.5f ? a : b;
}

/* extrapolate one value from end point e with the slope of (o -> e), kept within 0.5 .. 2 x e */
static float rp_ext(float o, float e, float t)
{
    float v = rp_lerp(o, e, t);
    if (e <= 0)
        return e;
    return rp_lim(v, e * 0.5f, e * 2.0f);
}

/* r sorted by um (rp_sort), n >= 0 points. Returns how (RP_NONE when n == 0 or um <= 0). */
static int rp_eval(const struct rp_row *r, int n, int um, float maxms, float maxwait, struct rp_val *v)
{
    int i;
    v->how = RP_NONE;
    v->near = -1;
    v->b = v->n = v->wb = v->wn = 0;
    if (n <= 0 || um <= 0)
        return RP_NONE;
    for (i = 0; i < n; i++)
        if (r[i].um - um <= 1 && um - r[i].um <= 1) {
            v->b = r[i].b;
            v->n = r[i].n;
            v->wb = r[i].wb;
            v->wn = r[i].wn;
            v->near = i;
            v->how = RP_EXACT;
            goto out;
        }
    if (n == 1) {
        v->b = r[0].b;
        v->n = r[0].n;
        v->wb = r[0].wb;
        v->wn = r[0].wn;
        v->near = 0;
        v->how = RP_EXTRAP;
        goto out;
    }
    if (um < r[0].um || um > r[n - 1].um) {
        int e = um < r[0].um ? 0 : n - 1, o = e ? n - 2 : 1;
        float t = (float)(um - r[o].um) / (float)(r[e].um - r[o].um);
        v->b = rp_ext(r[o].b, r[e].b, t);
        v->n = rp_ext(r[o].n, r[e].n, t);
        v->wb = r[e].wb;                                /* waits are not extrapolated */
        v->wn = r[e].wn;
        v->near = e;
        v->how = RP_EXTRAP;
        goto out;
    }
    for (i = 0; i + 1 < n; i++)
        if (um > r[i].um && um < r[i + 1].um) {
            float t = (float)(um - r[i].um) / (float)(r[i + 1].um - r[i].um);
            v->b = rp_lerp(r[i].b, r[i + 1].b, t);
            v->n = rp_lerp(r[i].n, r[i + 1].n, t);
            v->wb = rp_wait(r[i].wb, r[i + 1].wb, t);
            v->wn = rp_wait(r[i].wn, r[i + 1].wn, t);
            v->near = t < 0.5f ? i : i + 1;
            v->how = RP_INTERP;
            break;
        }
out:
    v->b = rp_lim(v->b, 0, maxms);
    v->n = rp_lim(v->n, 0, maxms);
    v->wb = rp_lim(v->wb, 0, maxwait);
    v->wn = rp_lim(v->wn, 0, maxwait);
    return v->how;
}

/* Layer schedule of a profile: layers 0 .. nb-1 bottom, the next nt layers step evenly from bottom to normal (both ends excluded:
 * nt = 1 gives the middle value), then normal. Returns the class (0 bottom, 1 transition, 2 normal) and the exposure in *ms. */
static int rp_layer(int layer, int nb, int nt, float b, float n, float *ms)
{
    if (nb < 0)
        nb = 0;
    if (nt < 0)
        nt = 0;
    if (layer < nb) {
        *ms = b;
        return 0;
    }
    if (layer < nb + nt) {
        *ms = b + (n - b) * (float)(layer - nb + 1) / (float)(nt + 1);
        return 1;
    }
    *ms = n;
    return 2;
}

#endif
