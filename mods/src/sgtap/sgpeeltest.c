/* Host unit tests for sgpeel.c (compile with: gcc -Wall -Wextra -Werror sgpeeltest.c -o /tmp/sgpeeltest && /tmp/sgpeeltest) */
#include <assert.h>
#include <stdio.h>
#include "sgpeel.c"

static void test_front_part_with_buoyancy(void)
{
    struct sp_cfg cfg;
    struct sp_geom gm = {1, 1.5, 0.05, 0.20, 1};
    struct sp_det d;
    int trig = 0;

    sp_cfg_defaults(&cfg);
    cfg.on = 1;
    cfg.min_deg = 50;
    cfg.base_layers = 10;
    cfg.vis_mode = 2; /* Always */
    sp_cfg_clamp(&cfg);
    sp_det_start(&d, &cfg, &gm, 25, 0.0, 1.0);
    /* Front part: calibrated geom ~39 deg, clamped up by min_deg=50 (no +0.5*win_deg inflation) */
    assert(d.geom_deg > 34.0 && d.geom_deg < 44.0);
    assert(d.gate_deg == 50.0);

    /* Simulate peel peak at 25 deg (-180 g), settling to -65 g buoyancy offset (NEVER zero!) */
    for (int deg = 0; deg <= 140; deg += 2) {
        double g;
        if (deg < 25) g = -180.0 * (deg / 25.0);
        else if (deg < 35) g = -180.0 + 115.0 * ((deg - 25.0) / 10.0);
        else g = -65.0 - 0.05 * (deg - 35.0); /* gentle buoyancy drift */
        if (sp_det_feed(&d, &cfg, g, (double)deg) & 1) {
            trig = 1;
            break;
        }
    }
    assert(trig == 1);
    assert(d.trig_deg >= 50.0 && d.trig_deg <= 54.0);
    printf("PASS test_front_part_with_buoyancy: geom=%.1f gate=%.1f trig=%.1f\n",
           d.geom_deg, d.gate_deg, d.trig_deg);
}

static void test_single_center_object_modes_and_scale(void)
{
    struct sp_cfg cfg;
    /* Observed live print: single centered object Area=2.4 cm^2, HingeY=55%, Zones=1 */
    struct sp_geom gm = {1, 2.4, 0.35, 0.55, 1};
    struct sp_det d;

    sp_cfg_defaults(&cfg);
    cfg.on = 1;
    cfg.min_deg = 50;
    cfg.base_layers = 10;
    cfg.win_deg = 6.0;
    cfg.grad_g = 10.0;
    cfg.band_g = 12.0;

    /* Mode 1 (Multi-part only): single zone must NOT inflate gate above min_deg=50 */
    cfg.vis_mode = 1;
    cfg.geom_pct = 100;
    sp_cfg_clamp(&cfg);
    sp_det_start(&d, &cfg, &gm, 273, 0.0, 1.0);
    assert(d.gate_deg == 50.0);
    assert(d.vfast_gate == 0.0);

    /* Mode 2 (Always) at 100%: calibrated geom ~47.7 deg -> still <= min_deg=50 (no jump to 65 deg!) */
    cfg.vis_mode = 2;
    cfg.geom_pct = 100;
    sp_cfg_clamp(&cfg);
    sp_det_start(&d, &cfg, &gm, 273, 0.0, 1.0);
    assert(d.geom_deg > 44.0 && d.geom_deg < 51.0);
    assert(d.gate_deg == 50.0);

    /* Mode 2 (Always) at 140% (conservative user tuning): raises geom_deg above min_deg */
    cfg.geom_pct = 140;
    sp_cfg_clamp(&cfg);
    sp_det_start(&d, &cfg, &gm, 273, 0.0, 1.0);
    assert(d.geom_deg > 54.0 && d.geom_deg < 62.0);
    assert(d.gate_deg == d.geom_deg);

    /* Mode 2 (Always) at 75% (aggressive user tuning): reduces geom_deg */
    cfg.geom_pct = 75;
    sp_cfg_clamp(&cfg);
    sp_det_start(&d, &cfg, &gm, 273, 0.0, 1.0);
    assert(d.geom_deg < 44.0);
    assert(d.gate_deg == 50.0);

    printf("PASS test_single_center_object_modes_and_scale: geom75=%.1f gate=%.1f\n",
           d.geom_deg, d.gate_deg);
}

static void test_multipart_hinge_protection(void)
{
    struct sp_cfg cfg;
    struct sp_geom gm = {1, 6.0, 0.10, 0.90, 2};
    struct sp_det d;
    int trig = 0, vfast_ok = 0;

    sp_cfg_defaults(&cfg);
    cfg.on = 1;
    cfg.min_deg = 50;
    cfg.base_layers = 10;
    cfg.vis_mode = 1; /* Multi-part only: MUST engage because zones == 2 */
    cfg.geom_pct = 100;
    sp_cfg_clamp(&cfg);
    sp_det_start(&d, &cfg, &gm, 25, 0.0, 1.0);
    /* Rear part at ymax=0.90 -> geom ~68 deg, gate == geom, vfast_gate == geom */
    assert(d.geom_deg > 62.0 && d.geom_deg < 76.0);
    assert(d.gate_deg == d.geom_deg);
    assert(d.vfast_gate == d.geom_deg);

    /* Part 1 peels at 25 deg (-150 g), quiet plateau 35..70 deg, Part 2 peels at 88 deg (-220 g), flat after 96 deg */
    for (int deg = 0; deg <= 140; deg += 2) {
        double g = -40.0;
        int ev;
        if (deg < 25) g = -150.0 * (deg / 25.0);
        else if (deg < 33) g = -150.0 + 110.0 * ((deg - 25.0) / 8.0);
        else if (deg < 72) g = -40.0; /* false quiet gap between Part 1 and Part 2! */
        else if (deg < 88) g = -40.0 - 180.0 * ((deg - 72.0) / 16.0);
        else if (deg < 96) g = -220.0 + 170.0 * ((deg - 88.0) / 8.0);
        else g = -50.0;
        ev = sp_det_feed(&d, &cfg, g, (double)deg);
        if (ev & 2) {
            assert(deg >= d.vfast_gate);
            vfast_ok = 1;
        }
        if (ev & 1) {
            trig = 1;
            break;
        }
    }
    assert(vfast_ok == 1);
    assert(trig == 1);
    /* Must NOT trigger in 35..65 deg gap; must wait until after gate (~68) / Part 2 peel */
    assert(d.trig_deg >= d.gate_deg);
    printf("PASS test_multipart_hinge_protection: geom=%.1f gate=%.1f trig=%.1f\n",
           d.geom_deg, d.gate_deg, d.trig_deg);
}

static void test_invalid_image_fallback(void)
{
    struct sp_cfg cfg;
    struct sp_geom gm = {0, 0.0, 0.0, 0.0, 0};
    struct sp_det d;

    sp_cfg_defaults(&cfg);
    cfg.on = 1;
    cfg.base_layers = 10;
    cfg.vis_mode = 1; /* Multi-part mode must fail safe when no image is available */
    sp_cfg_clamp(&cfg);
    sp_det_start(&d, &cfg, &gm, 25, 0.0, 1.0);
    assert(d.geom_deg >= 120.0);
    assert(d.gate_deg >= 120.0);
    assert(d.vfast_gate >= 120.0);
    printf("PASS test_invalid_image_fallback: geom=%.1f gate=%.1f\n", d.geom_deg, d.gate_deg);
}

static void test_suction_plateau_blocked(void)
{
    struct sp_cfg cfg;
    struct sp_geom gm = {1, 8.0, 0.20, 0.45, 1};
    struct sp_det d;
    int trig = 0;

    sp_cfg_defaults(&cfg);
    cfg.on = 1;
    cfg.base_layers = 10;
    cfg.vis_mode = 1;
    sp_cfg_clamp(&cfg);
    sp_det_start(&d, &cfg, &gm, 30, 0.0, 1.0);

    /* Pulls steady -300 g from 40..90 deg (wide suction plateau!), finally pops at 95 deg to -30 g */
    for (int deg = 0; deg <= 140; deg += 2) {
        double g;
        if (deg < 40) g = -300.0 * (deg / 40.0);
        else if (deg < 90) g = -300.0; /* flat bottom of suction cup! */
        else if (deg < 96) g = -300.0 + 270.0 * ((deg - 90.0) / 6.0);
        else g = -30.0;
        if (sp_det_feed(&d, &cfg, g, (double)deg) & 1) {
            trig = 1;
            break;
        }
    }
    assert(trig == 1);
    /* Must NOT trigger during 40..90 deg flat suction plateau! */
    assert(d.trig_deg >= 106.0 && d.trig_deg <= 114.0);
    printf("PASS test_suction_plateau_blocked: geom=%.1f gate=%.1f trig=%.1f\n",
           d.geom_deg, d.gate_deg, d.trig_deg);
}

static void test_base_layer_floor(void)
{
    struct sp_cfg cfg;
    struct sp_geom gm = {1, 1.0, 0.05, 0.15, 1};
    struct sp_det d;
    int trig = 0;

    sp_cfg_defaults(&cfg);
    cfg.on = 1;
    cfg.vis_mode = 0;
    sp_cfg_clamp(&cfg);
    sp_det_start(&d, &cfg, &gm, 3, 0.0, 1.0); /* layer 3 <= base_layers(30) */
    assert(d.gate_deg >= 110.0);
    for (int deg = 0; deg <= 140; deg += 2) {
        if (sp_det_feed(&d, &cfg, -20.0, (double)deg) & 1) {
            trig = 1;
            break;
        }
    }
    assert(trig == 1 && d.trig_deg >= 110.0);
    printf("PASS test_base_layer_floor: gate=%.1f trig=%.1f\n", d.gate_deg, d.trig_deg);
}

static void test_16k_5hz_sparse_samples(void)
{
    struct sp_cfg cfg;
    struct sp_geom gm = {1, 2.0, 0.05, 0.25, 1};
    struct sp_det d;
    int trig = 0;

    sp_cfg_defaults(&cfg);
    cfg.on = 1;
    cfg.base_layers = 10;
    cfg.vis_mode = 2;
    sp_cfg_clamp(&cfg);
    sp_det_start(&d, &cfg, &gm, 25, 0.0, 1.0);

    /* 16K UART 5 Hz @ 72 deg/s -> samples every 14 degrees! */
    for (int deg = 0; deg <= 140; deg += 14) {
        double g = (deg == 14) ? -140.0 : (deg == 28 ? -55.0 : -50.0);
        if (sp_det_feed(&d, &cfg, g, (double)deg) & 1) {
            trig = 1;
            break;
        }
    }
    assert(trig == 1 && d.trig_deg >= d.gate_deg && d.trig_deg <= 90.0);
    printf("PASS test_16k_5hz_sparse_samples: gate=%.1f trig=%.1f\n", d.gate_deg, d.trig_deg);
}

int main(void)
{
    test_front_part_with_buoyancy();
    test_single_center_object_modes_and_scale();
    test_multipart_hinge_protection();
    test_invalid_image_fallback();
    test_suction_plateau_blocked();
    test_base_layer_floor();
    test_16k_5hz_sparse_samples();
    printf("ALL SMART PEEL UNIT TESTS PASSED!\n");
    return 0;
}
