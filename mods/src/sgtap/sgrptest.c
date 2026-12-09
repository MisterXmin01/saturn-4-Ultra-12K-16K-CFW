/*
 * sgrptest.c - host test of the resin profile interpolation (sgrp.h).
 *   gcc -Wall -Wextra -o /tmp/sgrptest mods/src/sgtap/sgrptest.c && /tmp/sgrptest
 * Exit code 0 = all checks passed.
 */
#include <stdio.h>
#include <math.h>
#include "sgrp.h"

static int fails;

static void chk(const char *what, float got, float want)
{
    if (fabsf(got - want) > 0.51f) {
        printf("FAIL %s: got %.1f want %.1f\n", what, got, want);
        fails++;
    }
}

static void chki(const char *what, int got, int want)
{
    if (got != want) {
        printf("FAIL %s: got %d want %d\n", what, got, want);
        fails++;
    }
}

int main(void)
{
    /* the owner's example: points at 0.02, 0.05 and 0.1 mm, a file sliced at 0.06 mm (lines in any order) */
    struct rp_row r[8] = {
        {100, 40000, 4000, 0, 0},
        {20, 25000, 1500, 0, 0},
        {50, 30000, 2500, 5000, 3000},
    };
    struct rp_val v;
    int n = rp_sort(r, 3);
    chki("sorted count", n, 3);
    chki("sorted first", r[0].um, 20);
    chki("sorted last", r[2].um, 100);

    chki("0.06 how", rp_eval(r, n, 60, 60000, 900000, &v), RP_INTERP);
    chk("0.06 normal", v.n, 2500 + (4000 - 2500) * 0.2f);            /* 2800 */
    chk("0.06 bottom", v.b, 30000 + (40000 - 30000) * 0.2f);         /* 32000 */
    chk("0.06 wait normal (one side has none: the nearer point's)", v.wn, 3000);
    chki("0.06 nearest", v.near, 1);

    chki("0.05 how", rp_eval(r, n, 50, 60000, 900000, &v), RP_EXACT);
    chk("0.05 normal", v.n, 2500);
    chki("0.051 exact within 1 um", rp_eval(r, n, 51, 60000, 900000, &v), RP_EXACT);

    chki("0.035 how", rp_eval(r, n, 35, 60000, 900000, &v), RP_INTERP);
    chk("0.035 normal", v.n, 2000);
    chk("0.035 wait normal", v.wn, 3000);

    /* beyond the points: slope of the last two, limited to 0.5 .. 2 x the end value */
    chki("0.15 how", rp_eval(r, n, 150, 60000, 900000, &v), RP_EXTRAP);
    chk("0.15 normal", v.n, 5500);
    chki("0.3 how", rp_eval(r, n, 300, 60000, 900000, &v), RP_EXTRAP);
    chk("0.3 normal (2x cap)", v.n, 8000);
    chk("0.3 bottom (cap 60 s)", v.b, 60000);
    chki("0.01 how", rp_eval(r, n, 10, 60000, 900000, &v), RP_EXTRAP);
    chk("0.01 normal", v.n, 1500 - 1000.0f / 3.0f);
    chki("0.001 how", rp_eval(r, n, 1, 60000, 900000, &v), RP_EXTRAP);
    chk("0.001 normal", v.n, 2500 - 1000.0f * 49.0f / 30.0f);       /* 866.7, above the 0.5x floor */
    {
        struct rp_row s2[2] = {{20, 1, 1500, 0, 0}, {50, 1, 4000, 0, 0}};
        rp_eval(s2, 2, 1, 60000, 900000, &v);
        chk("steep: 0.5x floor", v.n, 750);
    }

    /* both points with a wait: blended */
    r[0].wn = 1000;
    rp_eval(r, n, 35, 60000, 900000, &v);
    chk("blended wait", v.wn, 2000);

    /* one point: used for every height */
    struct rp_row one[1] = {{50, 30000, 2500, 0, 0}};
    chki("one point how", rp_eval(one, 1, 80, 60000, 900000, &v), RP_EXTRAP);
    chk("one point normal", v.n, 2500);

    /* duplicates: the later line wins */
    struct rp_row d[3] = {{50, 1, 1000, 0, 0}, {20, 1, 500, 0, 0}, {50, 1, 2000, 0, 0}};
    n = rp_sort(d, 3);
    chki("dedup count", n, 2);
    rp_eval(d, n, 50, 60000, 900000, &v);
    chk("dedup later wins", v.n, 2000);

    chki("no points", rp_eval(d, 0, 50, 60000, 900000, &v), RP_NONE);
    chki("no height", rp_eval(d, n, 0, 60000, 900000, &v), RP_NONE);

    /* layer schedule: 3 bottom (30 s), 4 transition, normal 2 s */
    {
        float ms;
        chki("sched bottom class", rp_layer(2, 3, 4, 30000, 2000, &ms), 0);
        chk("sched bottom", ms, 30000);
        chki("sched first trans class", rp_layer(3, 3, 4, 30000, 2000, &ms), 1);
        chk("sched first trans", ms, 24400);            /* 30000 - 28000 * 1/5 */
        rp_layer(6, 3, 4, 30000, 2000, &ms);
        chk("sched last trans", ms, 7600);              /* 30000 - 28000 * 4/5 */
        chki("sched normal class", rp_layer(7, 3, 4, 30000, 2000, &ms), 2);
        chk("sched normal", ms, 2000);
        rp_layer(0, 0, 0, 30000, 2000, &ms);
        chk("sched no bottom", ms, 2000);
        rp_layer(1, 1, 1, 10000, 2000, &ms);
        chk("sched one trans = middle", ms, 6000);
    }

    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
