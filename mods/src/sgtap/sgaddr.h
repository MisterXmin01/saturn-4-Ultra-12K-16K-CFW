/*
 * sgaddr.h - fixed addresses, structure offsets, and hardware capabilities of the stock
 * app (chitu), one profile per supported printer / board revision.
 *
 * Build-time target selection (auto-selected by tools/targets.py -> build_mod.sh -> build_sgtap.sh):
 *   (default) / -DSGTAP_TARGET_S4U16K_REVA   Saturn 4 Ultra 16K Rev A, V1.5.9  (zhinengpai-3dbs009)
 *   -DSGTAP_TARGET_S4U12K_REVA               Saturn 4 Ultra 12K Rev A, V1.5.3  (zhinengpai-3ds006)
 *   -DSGTAP_TARGET_S4U12K_REVB               Saturn 4 Ultra 12K Rev B, V1.5.3B (zhinengpai-3ds006s)
 *   (future) -DSGTAP_TARGET_S4U16K_REVB      Saturn 4 Ultra 16K Rev B
 *
 * Optional safety override:
 *   -DSGTAP_READONLY=1   disable all stores into print struct P / live machine settings (observe-only)
 *
 * Every address and code-word signature table below is verified against the corresponding stock chitu
 * binary by tools/analysis/check_addrs.py (see docs/port_12k.txt). Every module still verifies its
 * code-word table at startup and switches itself off if any word differs from the running binary.
 */
#ifndef SGADDR_H
#define SGADDR_H

#if defined(SGTAP_TARGET_S4U12K_REVA) || defined(SGTAP_TARGET_S4U12K_REVB)
#define SGTAP_12K 1
#endif

#ifndef SGTAP_READONLY
#define SGTAP_READONLY 0
#endif
#define SG_READONLY SGTAP_READONLY

#if defined(SGTAP_TARGET_S4U12K_REVB)
/* ---- Saturn 4 Ultra 12K Rev B (V1.5.3B, zhinengpai-3ds006s) ---- */
#define SG_BOARD        "12K Rev B V1.5.3B"
#define SG_HAS_HEATER   0
#define SG_GAUGE_CS1237 1               /* /dev/cs1237_device (cs1237.ko, 40 Hz, PGA 128), not /dev/ttyS1 */
#define SG_UISLEEP      1               /* patch_cpu.py ported to 12K Rev B */
#define SG_U_LOOP       0x18898u
#define SG_U_BACK       0x188a0u
#define SG_U_STUB       0x2b6788u
#define SG_U_PLT        0x18598u
#define SG_TILT_PORTED  1               /* fq6630 tilt driver verified for 12K Rev B */
#define SG_T_OBJS       0x2f3aa8u
#define SG_T_OPS_ROM    0x206654u
#define SG_T_MUTEX      0x396018u
#define SG_T_WREG       0x7e040u
#define SG_T_RREG       0x7e154u
#define SG_T_MOVE       0x7e6e0u
#define SG_B_QUEUE      0x2f29d0u
#define SG_B_QSEND      0xded60u
#define SG_TR_CUR       0x2f2a98u
#define SG_TR_FLAG      0x2d73c9u
#define SG_PPTR         0x2e04d8u       /* print object 0x2dffc0 + 0x518 -> print struct P */
#define SG_PSTATE       0x2f7434u       /* printer state word (10 = printing) */
#define SG_MACH         0x394550u       /* live machine settings */
#define SG_UI           0x394930u       /* live UI settings */
#define SG_UI_EMODE     0xa68u          /* UI + this: -1 = exposure ends on P+SG_PO_EXPO */
#define SG_MS_LEVEL     0x1f8u          /* machine: sg_leveing_ths (I205 E) */
#define SG_MS_FOREIGN   0x204u          /* machine: sg_foregin_triger_ths (I206 C) */
#define SG_Z_PTR        0x2eeee4u       /* axis structs [axis] */
#define SG_Z_MOVE       0x4f104u
#define SG_Z_STOP       0x4f0a0u
#define SG_Z_ARMED      0x2f2a4cu       /* CS1237 state 0x2f29fc + 0x50 */
#define SG_SAVE_MACH    0x63964u
#define SG_SAVE_UI      0x63998u
#define SG_T_PROF       0x394660u
#define SG_T_PROFPTR    0x2f2840u
#define SG_PO_HDR       0xf8
#define SG_PO_BOT       0x100
#define SG_PO_TRANS     0x104
#define SG_PO_ZT        0x210           /* target Z of the layer (float mm) */
#define SG_PO_THK       0x218           /* file general layer height (float mm) */
#define SG_PO_UV        0x238
#define SG_PO_EXPO      0x23c           /* exposure time (float ms) */
#define SG_PO_EXTRA     0x240           /* light off time */
#define SG_PO_WAIT      0x24c           /* rest time after drop (wait after retract) */
#define SG_PO_LAYER     0x29c
#define SG_PO_STATE     0x2f3
#define SG_PO_FLAG      0x2f4           /* 1 = exposing */
#define SG_PO_START     0x300           /* wait start (u64 ms) */
#define SG_PO_XSTART    0x310           /* exposure start (u64 ms) */
#define SG_RAMP         0x7b320u
#define SG_RAMP_W1      0xe3024a98u     /* movw r4, #0x2a98 (current ramp object 0x2f2a98) */
#define SG_RAMP_W3      0xe3045550u     /* movw r5, #0x4550 (machine 0x394550) */
#define SG_DSP_MUTEX    0x396000u       /* SPI transport pthread_mutex_t */
#define SG_DSP_CHAN     0x7c9e0u        /* void spi_chan(unsigned ch): 0 display, 1 motor/FPGA PWM */
#define SG_DSP_PWM      0x81914u        /* int pwm_set(int ch, int pct): ch2 fan (SoC pwm1), ch3 UV (Rev B: FPGA pwm0) */
#define SG_DSP_PWM_FREQ 0x818f4u        /* int pwm_set_freq(int ch, int hz): SoC pwm1 period in Hz */
#define SG_DSP_PWM_GET  0x81944u        /* int pwm_get(int ch) */
#define SG_PWM_UV_CH    3
#define SG_PWM_FAN_CH   2
#define SG_MS_FAN_FREQ  0xccu           /* machine: fan PWM frequency Hz (stock 200) */
#define SG_MS_FAN_PWM   0xe0u           /* machine: fan PWM duty 0..255 (read by fan_ctrl) */
#define SG_UV_TEMP      0x2f3bbcu       /* float UV LED temp degC (0x2f3ab0 + 0x10c) */
#define SG_MX_UVON      0x7b724u        /* void uv_ctrl(int mode, int pwm): (2, u8 P+0x238) on, (1, 0) off */

static const struct { uint32_t a, w; } fan_sig_target[] = {
    {0x818f4, 0xe3510000}, {0x818f8, 0xda000003}, {0x818fc, 0xe30733fc},
    {0x81914, 0xe3510000}, {0x81918, 0xba000003}, {0x8191c, 0xe30733fc},
    {0x81944, 0xe30733fc}, {0x81948, 0xe340302d}, {0x8194c, 0xe7930180},
    {0x83348, 0xe3033ab0}, {0x8334c, 0xe340302f}, {0x83354, 0xed938a43},
    {0x7b6ec, 0xedd37a38}, {0x7b6f0, 0xe3a00002}, {0x7b710, 0xea00187f},
};

static const struct { uint32_t a, w; } dsp_sig_target[] = {
    {0x7c9e0, 0xe92d4070}, {0x7c9e4, 0xe30351f0}, {0x7c9e8, 0xe340502f},
    {0x7ca94, 0xe92d4030}, {0x7ca98, 0xe3064000}, {0x7caa0, 0xe3404039},
    {0x81914, 0xe3510000}, {0x81918, 0xba000003}, {0x8191c, 0xe30733fc},
    {0x81944, 0xe30733fc}, {0x81948, 0xe340302d}, {0x8194c, 0xe7930180},
    {0x7b724, 0xe3500001}, {0x7b728, 0x9a00000a}, {0x7b72c, 0xe3500002},
    {0x777f4, 0xedd47a8e}, {0x777f8, 0xe3a00002}, {0x77808, 0xeb000fc5},
};

static const struct { uint32_t a, w; } e_sig_target[] = {
    {0x7714c, 0xe3045930}, {0x77150, 0xe3405039}, {0x77154, 0xe5953a68}, {0x77158, 0xe3730001}, {0x7715c, 0x0a00004b},
    {0x77290, 0xeb014938}, {0x77294, 0xe2843e31}, {0x77298, 0xe1c320d0}, {0x7729c, 0xe0500002}, {0x772a0, 0xe0c11003},
    {0x772a4, 0xebfe833c}, {0x772a8, 0xedd47a8f}, {0x772ac, 0xee070a10}, {0x772b0, 0xeeb47ae7}, {0x772b4, 0xeef1fa10},
    {0x772b8, 0xdaffff91},
};
static const struct { uint32_t a, w; } w_sig_target[] = {
    {0x76998, 0xeb014b76}, {0x7699c, 0xe3a03002}, {0x769a0, 0xe5c432f3}, {0x769a4, 0xe5840300}, {0x769a8, 0xe5841304},
    {0x77134, 0xe5d432f3}, {0x77138, 0xe3530002}, {0x7713c, 0x0a0000f1}, {0x77508, 0xe3043550}, {0x7750c, 0xe3403039},
    {0x77510, 0xed9f7a11}, {0x77514, 0xedd37a62}, {0x77518, 0xeef47ac7}, {0x7751c, 0xeef1fa10}, {0x77560, 0xed948a93},
    {0x77564, 0xeb014883}, {0x77568, 0xe2843c03}, {0x7756c, 0xe1c320d0}, {0x77570, 0xe0500002}, {0x77574, 0xe0c11003},
    {0x77578, 0xebfe8287}, {0x7757c, 0xedd47a90}, {0x77580, 0xee787a27}, {0x77584, 0xee070a10}, {0x77588, 0xeeb47ae7},
    {0x731a4, 0xe59420f8}, {0x731a8, 0xe594329c}, {0x731ac, 0xe2822a01}, {0x731b0, 0xe2833001}, {0x731b4, 0xe5922010},
    {0x731b8, 0xe1530002},
};
static const struct { uint32_t a, w; } h_sig_target[] = {
    {0x4f104, 0xe92d43f0}, {0x4f108, 0xe30e4ee4}, {0x4f10c, 0xe340402e}, {0x4f110, 0xeef70ac0}, {0x4f0a0, 0xe30e3ee4},
    {0x4f0a4, 0xe340302e}, {0x4f0a8, 0xe92d4070}, {0x4f0ac, 0xe1a06000}, {0x63964, 0xe92d4070}, {0x63968, 0xe3024404},
    {0x63978, 0xe3000074}, {0x6397c, 0xe3400034}, {0x63980, 0xebfffa8c}, {0x63994, 0xe8bd8070}, {0x63998, 0xe92d4070},
    {0x6399c, 0xe3024404}, {0x639ac, 0xe30f0870}, {0x639b0, 0xe3400033}, {0x639b4, 0xebfffed0}, {0x639c8, 0xe8bd8070},
    {0xb4484, 0xe3073430}, {0xb4488, 0xe340302f}, {0xb448c, 0xe5930004}, {0xb4490, 0xe12fff1e},
};
static const struct { uint32_t a, w; } t_sig_target[] = {
    {0x7e6e0, 0xe92d41f0}, {0x7e6e4, 0xe3045550}, {0x7e6f4, 0xe3060018}, {0x7e6f8, 0xe3400039},
    {0x7e7c8, 0xe3a01021}, {0x7e7d0, 0xebfffe5f}, {0x7e7d8, 0xe3a0102d}, {0x7e7e0, 0xe0882002},
    {0x7e7e4, 0xebfffe15}, {0x7e7f0, 0xe3a01027}, {0x7e7f4, 0xebfffe11}, {0x7e7f8, 0xe3570000},
    {0x7e800, 0xe3a0102c}, {0x7e81c, 0xe3060018}, {0x7e820, 0xe3400039}, {0x7e830, 0xe3012999},
    {0x7e834, 0xe3a0102c}, {0x7e83c, 0xebfffdff}, {0x7e040, 0xe92d4ff0}, {0x7e044, 0xe24dd02c},
    {0x7e048, 0xe6ef3072}, {0x7e04c, 0xe1a0bc22}, {0x7e050, 0xe3818080}, {0x7e154, 0xe92d4ff0},
    {0x7e158, 0xe24dd06c}, {0x7e15c, 0xe1a09001}, {0x7e160, 0xe1a0b002}, {0x7e164, 0xe58d203c},
    {0x7e20c, 0xe359006f}, {0x7e210, 0x13590035}, {0x7e214, 0xe2492021}, {0x7e218, 0x03a03001},
    {0x7e21c, 0x13a03000}, {0x7e220, 0xe3520001}, {0x7e224, 0x93833001}, {0x7e228, 0xe153000a},
    {0x7e22c, 0x1a000049}, {0x82fc0, 0xe1853006}, {0x82fc4, 0xe3570001}, {0x82fc8, 0x03530000},
    {0x82fcc, 0x0a000009}, {0x82fd0, 0xe598c018}, {0x82fd4, 0xe1a03007}, {0x82fd8, 0xe1a02006},
    {0x82fdc, 0xe1a01005}, {0x82fe0, 0xe1a00004}, {0x82fe4, 0xe59ce00c}, {0x82fe8, 0xe1a0c00e},
    {0x82fec, 0xe28dd010}, {0x82ff0, 0xe8bd41f0}, {0x82ff4, 0xe12fff1c}, {0x206654, 0x0007e3b8},
    {0x206658, 0x00000000}, {0x20665c, 0x0007e6a0}, {0x206660, 0x0007e6e0}, {0x206664, 0x0007e884},
    {0x206668, 0x0007e8e4}, {0x20666c, 0x0007e9c4}, {0x206670, 0x0007e9fc}, {0x206674, 0x0007e9f4},
    {0x206678, 0x00000000}, {0x20667c, 0x00000000}, {0x206680, 0x0007e940}, {0x206684, 0x0007e844},
    {0x206688, 0x0007eac4}, {0x20668c, 0x0007ebb0},
};
static const struct { uint32_t a, w; } tp_sig_target[] = {
    {0x76fe4, 0xe59f2024}, {0x76fe8, 0xe3023840}, {0x76fec, 0xe340302f}, {0x76ff0, 0xe5832000},
    {0x77010, 0x00394660}, {0x77014, 0x00394698}, {0x7346c, 0xe3027840}, {0x73470, 0xe340702f},
    {0x7347c, 0xe597c000}, {0x6111c, 0xedd44a44}, {0x611c8, 0xe5946144}, {0x7a494, 0xe3043550},
    {0x7a498, 0xe3403039}, {0x7a49c, 0xe593c0ec}, {0x7a4b8, 0xe5dee012}, {0x7a4d0, 0xe30239d0},
    {0x7a4ec, 0xe5930000}, {0x7a4fc, 0xeb019217},
};
static const struct { uint32_t a, w; } tr_sig_target[] = {
    {0x7b324, 0xe3024a98}, {0x7b328, 0xe340402f}, {0x7b32c, 0xe3045550}, {0x7b330, 0xe3405039},
    {0x7b334, 0xe5d42000}, {0x7b338, 0xe5d41001}, {0x7b344, 0xe5d52102}, {0x7b350, 0xe5d43000},
    {0x7b354, 0xe5d52101}, {0x7b35c, 0x030733c8}, {0x7b360, 0x0340302d},
};

#elif defined(SGTAP_TARGET_S4U12K_REVA)
/* ---- Saturn 4 Ultra 12K Rev A (V1.5.3, zhinengpai-3ds006) ---- */
#define SG_BOARD        "12K Rev A V1.5.3"
#define SG_HAS_HEATER   0
#define SG_GAUGE_CS1237 1               /* /dev/cs1237_device (cs1237.ko, 40 Hz, PGA 128), not /dev/ttyS1 */
#define SG_UISLEEP      1               /* patch_cpu.py ported to 12K Rev A */
#define SG_U_LOOP       0x18894u
#define SG_U_BACK       0x1889cu
#define SG_U_STUB       0x2b6638u
#define SG_U_PLT        0x18598u
#define SG_TILT_PORTED  1               /* fq6630 tilt driver verified for 12K Rev A */
#define SG_T_OBJS       0x2f2aa8u
#define SG_T_OPS_ROM    0x20656cu
#define SG_T_MUTEX      0x395018u
#define SG_T_WREG       0x7df58u
#define SG_T_RREG       0x7e06cu
#define SG_T_MOVE       0x7e5f8u
#define SG_B_QUEUE      0x2f19d0u
#define SG_B_QSEND      0xdec78u
#define SG_TR_CUR       0x2f1a98u
#define SG_TR_FLAG      0x2d63c9u
#define SG_PPTR         0x2df4d8u       /* print object 0x2defc0 + 0x518 -> print struct P */
#define SG_PSTATE       0x2f6434u
#define SG_MACH         0x393550u
#define SG_UI           0x393930u
#define SG_UI_EMODE     0xa68u
#define SG_MS_LEVEL     0x1f8u
#define SG_MS_FOREIGN   0x204u
#define SG_Z_PTR        0x2edee4u
#define SG_Z_MOVE       0x4f104u
#define SG_Z_STOP       0x4f0a0u
#define SG_Z_ARMED      0x2f1a4cu       /* CS1237 state 0x2f19fc + 0x50 */
#define SG_SAVE_MACH    0x6387cu
#define SG_SAVE_UI      0x638b0u
#define SG_T_PROF       0x393660u
#define SG_T_PROFPTR    0x2f1840u
#define SG_PO_HDR       0xf8
#define SG_PO_BOT       0x100
#define SG_PO_TRANS     0x104
#define SG_PO_ZT        0x210
#define SG_PO_THK       0x218
#define SG_PO_UV        0x238
#define SG_PO_EXPO      0x23c
#define SG_PO_EXTRA     0x240
#define SG_PO_WAIT      0x24c
#define SG_PO_LAYER     0x29c
#define SG_PO_STATE     0x2f3
#define SG_PO_FLAG      0x2f4
#define SG_PO_START     0x300
#define SG_PO_XSTART    0x310
#define SG_RAMP         0x7b238u
#define SG_RAMP_W1      0xe3014a98u     /* movw r4, #0x1a98 (current ramp object 0x2f1a98) */
#define SG_RAMP_W3      0xe3035550u     /* movw r5, #0x3550 (machine 0x393550) */
#define SG_DSP_MUTEX    0x395000u       /* SPI transport pthread_mutex_t */
#define SG_DSP_CHAN     0x7c8f8u        /* void spi_chan(unsigned ch): 0 display, 1 motor/FPGA PWM */
#define SG_DSP_PWM      0x8182cu        /* int pwm_set(int ch, int pct): ch2 fan (SoC pwm1), ch3 UV (Rev A: SoC pwm0) */
#define SG_DSP_PWM_FREQ 0x8180cu        /* int pwm_set_freq(int ch, int hz): SoC pwm1 period in Hz */
#define SG_DSP_PWM_GET  0x8185cu        /* int pwm_get(int ch) */
#define SG_PWM_UV_CH    3
#define SG_PWM_FAN_CH   2
#define SG_MS_FAN_FREQ  0xccu           /* machine: fan PWM frequency Hz (stock 200) */
#define SG_MS_FAN_PWM   0xe0u           /* machine: fan PWM duty 0..255 (read by fan_ctrl) */
#define SG_UV_TEMP      0x2f2bbcu       /* float UV LED temp degC (0x2f2ab0 + 0x10c) */
#define SG_MX_UVON      0x7b63cu        /* void uv_ctrl(int mode, int pwm): (2, u8 P+0x238) on, (1, 0) off */

static const struct { uint32_t a, w; } fan_sig_target[] = {
    {0x8180c, 0xe3510000}, {0x81810, 0xda000003}, {0x81814, 0xe30633fc},
    {0x8182c, 0xe3510000}, {0x81830, 0xba000003}, {0x81834, 0xe30633fc},
    {0x8185c, 0xe30633fc}, {0x81860, 0xe340302d}, {0x81864, 0xe7930180},
    {0x83260, 0xe3023ab0}, {0x83264, 0xe340302f}, {0x8326c, 0xed938a43},
    {0x7b604, 0xedd37a38}, {0x7b608, 0xe3a00002}, {0x7b628, 0xea00187f},
};

static const struct { uint32_t a, w; } dsp_sig_target[] = {
    {0x7c8f8, 0xe92d4070}, {0x7c8fc, 0xe30251f0}, {0x7c900, 0xe340502f},
    {0x7c9ac, 0xe92d4030}, {0x7c9b0, 0xe3054000}, {0x7c9b8, 0xe3404039},
    {0x8182c, 0xe3510000}, {0x81830, 0xba000003}, {0x81834, 0xe30633fc},
    {0x8185c, 0xe30633fc}, {0x81860, 0xe340302d}, {0x81864, 0xe7930180},
    {0x7b63c, 0xe3500001}, {0x7b640, 0x9a00000a}, {0x7b644, 0xe3500002},
    {0x7770c, 0xedd47a8e}, {0x77710, 0xe3a00002}, {0x77720, 0xeb000fc5},
};

static const struct { uint32_t a, w; } e_sig_target[] = {
    {0x77064, 0xe3035930}, {0x77068, 0xe3405039}, {0x7706c, 0xe5953a68}, {0x77070, 0xe3730001}, {0x77074, 0x0a00004b},
    {0x771a8, 0xeb014938}, {0x771ac, 0xe2843e31}, {0x771b0, 0xe1c320d0}, {0x771b4, 0xe0500002}, {0x771b8, 0xe0c11003},
    {0x771bc, 0xebfe8376}, {0x771c0, 0xedd47a8f}, {0x771c4, 0xee070a10}, {0x771c8, 0xeeb47ae7}, {0x771cc, 0xeef1fa10},
    {0x771d0, 0xdaffff91},
};
static const struct { uint32_t a, w; } w_sig_target[] = {
    {0x768b0, 0xeb014b76}, {0x768b4, 0xe3a03002}, {0x768b8, 0xe5c432f3}, {0x768bc, 0xe5840300}, {0x768c0, 0xe5841304},
    {0x7704c, 0xe5d432f3}, {0x77050, 0xe3530002}, {0x77054, 0x0a0000f1}, {0x77420, 0xe3033550}, {0x77424, 0xe3403039},
    {0x77428, 0xed9f7a11}, {0x7742c, 0xedd37a62}, {0x77430, 0xeef47ac7}, {0x77434, 0xeef1fa10}, {0x77478, 0xed948a93},
    {0x7747c, 0xeb014883}, {0x77480, 0xe2843c03}, {0x77484, 0xe1c320d0}, {0x77488, 0xe0500002}, {0x7748c, 0xe0c11003},
    {0x77490, 0xebfe82c1}, {0x77494, 0xedd47a90}, {0x77498, 0xee787a27}, {0x7749c, 0xee070a10}, {0x774a0, 0xeeb47ae7},
    {0x730bc, 0xe59420f8}, {0x730c0, 0xe594329c}, {0x730c4, 0xe2822a01}, {0x730c8, 0xe2833001}, {0x730cc, 0xe5922010},
    {0x730d0, 0xe1530002},
};
static const struct { uint32_t a, w; } h_sig_target[] = {
    {0x4f104, 0xe92d43f0}, {0x4f108, 0xe30d4ee4}, {0x4f10c, 0xe340402e}, {0x4f110, 0xeef70ac0}, {0x4f0a0, 0xe30d3ee4},
    {0x4f0a4, 0xe340302e}, {0x4f0a8, 0xe92d4070}, {0x4f0ac, 0xe1a06000}, {0x6387c, 0xe92d4070}, {0x63880, 0xe3014404},
    {0x63890, 0xe30f0074}, {0x63894, 0xe3400033}, {0x63898, 0xebfffa8c}, {0x638ac, 0xe8bd8070}, {0x638b0, 0xe92d4070},
    {0x638b4, 0xe3014404}, {0x638c4, 0xe30e0870}, {0x638c8, 0xe3400033}, {0x638cc, 0xebfffed0}, {0x638e0, 0xe8bd8070},
    {0xb439c, 0xe3063430}, {0xb43a0, 0xe340302f}, {0xb43a4, 0xe5930004}, {0xb43a8, 0xe12fff1e},
};
static const struct { uint32_t a, w; } t_sig_target[] = {
    {0x7e5f8, 0xe92d41f0}, {0x7e5fc, 0xe3035550}, {0x7e60c, 0xe3050018}, {0x7e610, 0xe3400039},
    {0x7e6e0, 0xe3a01021}, {0x7e6e8, 0xebfffe5f}, {0x7e6f0, 0xe3a0102d}, {0x7e6f8, 0xe0882002},
    {0x7e6fc, 0xebfffe15}, {0x7e708, 0xe3a01027}, {0x7e70c, 0xebfffe11}, {0x7e710, 0xe3570000},
    {0x7e718, 0xe3a0102c}, {0x7e734, 0xe3050018}, {0x7e738, 0xe3400039}, {0x7e748, 0xe3012999},
    {0x7e74c, 0xe3a0102c}, {0x7e754, 0xebfffdff}, {0x7df58, 0xe92d4ff0}, {0x7df5c, 0xe24dd02c},
    {0x7df60, 0xe6ef3072}, {0x7df64, 0xe1a0bc22}, {0x7df68, 0xe3818080}, {0x7e06c, 0xe92d4ff0},
    {0x7e070, 0xe24dd06c}, {0x7e074, 0xe1a09001}, {0x7e078, 0xe1a0b002}, {0x7e07c, 0xe58d203c},
    {0x7e124, 0xe359006f}, {0x7e128, 0x13590035}, {0x7e12c, 0xe2492021}, {0x7e130, 0x03a03001},
    {0x7e134, 0x13a03000}, {0x7e138, 0xe3520001}, {0x7e13c, 0x93833001}, {0x7e140, 0xe153000a},
    {0x7e144, 0x1a000049}, {0x82ed8, 0xe1853006}, {0x82edc, 0xe3570001}, {0x82ee0, 0x03530000},
    {0x82ee4, 0x0a000009}, {0x82ee8, 0xe598c018}, {0x82eec, 0xe1a03007}, {0x82ef0, 0xe1a02006},
    {0x82ef4, 0xe1a01005}, {0x82ef8, 0xe1a00004}, {0x82efc, 0xe59ce00c}, {0x82f00, 0xe1a0c00e},
    {0x82f04, 0xe28dd010}, {0x82f08, 0xe8bd41f0}, {0x82f0c, 0xe12fff1c}, {0x20656c, 0x0007e2d0},
    {0x206570, 0x00000000}, {0x206574, 0x0007e5b8}, {0x206578, 0x0007e5f8}, {0x20657c, 0x0007e79c},
    {0x206580, 0x0007e7fc}, {0x206584, 0x0007e8dc}, {0x206588, 0x0007e914}, {0x20658c, 0x0007e90c},
    {0x206590, 0x00000000}, {0x206594, 0x00000000}, {0x206598, 0x0007e858}, {0x20659c, 0x0007e75c},
    {0x2065a0, 0x0007e9dc}, {0x2065a4, 0x0007eac8},
};
static const struct { uint32_t a, w; } tp_sig_target[] = {
    {0x76efc, 0xe59f2024}, {0x76f00, 0xe3013840}, {0x76f04, 0xe340302f}, {0x76f08, 0xe5832000},
    {0x76f28, 0x00393660}, {0x76f2c, 0x00393698}, {0x73384, 0xe3017840}, {0x73388, 0xe340702f},
    {0x73394, 0xe597c000}, {0x61034, 0xedd44a44}, {0x610e0, 0xe5946144}, {0x7a3ac, 0xe3033550},
    {0x7a3b0, 0xe3403039}, {0x7a3b4, 0xe593c0ec}, {0x7a3d0, 0xe5dee012}, {0x7a3e8, 0xe30139d0},
    {0x7a404, 0xe5930000}, {0x7a414, 0xeb019217},
};
static const struct { uint32_t a, w; } tr_sig_target[] = {
    {0x7b23c, 0xe3014a98}, {0x7b240, 0xe340402f}, {0x7b244, 0xe3035550}, {0x7b248, 0xe3405039},
    {0x7b24c, 0xe5d42000}, {0x7b250, 0xe5d41001}, {0x7b25c, 0xe5d52102}, {0x7b268, 0xe5d43000},
    {0x7b26c, 0xe5d52101}, {0x7b274, 0x030633c8}, {0x7b278, 0x0340302d},
};

#else
/* ---- Saturn 4 Ultra 16K Rev A (V1.5.9, zhinengpai-3dbs009, default) ---- */
#define SG_BOARD        "16K Rev A V1.5.9"
#define SG_HAS_HEATER   1
#define SG_GAUGE_CS1237 0               /* UART /dev/ttyS1 strain gauge board (~5 Hz) */
#define SG_UISLEEP      1
#define SG_U_LOOP       0x188acu
#define SG_U_BACK       0x188b4u
#define SG_U_STUB       0x2c14b4u
#define SG_U_PLT        0x18598u
#define SG_TILT_PORTED  1
#define SG_T_OBJS       0x2fed30u
#define SG_T_OPS_ROM    0x210108u
#define SG_T_MUTEX      0x3a15a8u
#define SG_T_WREG       0x84ad0u
#define SG_T_RREG       0x84be4u
#define SG_T_MOVE       0x85178u
#define SG_B_QUEUE      0x2fdc28u
#define SG_B_QSEND      0xe86ecu
#define SG_TR_CUR       0x2fdd00u
#define SG_TR_FLAG      0x2e1681u
#define SG_PPTR         0x2eb6d8u
#define SG_PSTATE       0x30280cu
#define SG_MACH         0x39fa30u
#define SG_UI           0x39fe78u
#define SG_UI_EMODE     0xa70u
#define SG_MS_LEVEL     0x224u
#define SG_MS_FOREIGN   0x230u
#define SG_Z_PTR        0x2fa124u
#define SG_Z_MOVE       0x5361cu
#define SG_Z_STOP       0x535b8u
#define SG_Z_ARMED      0x2fdcb4u
#define SG_SAVE_MACH    0x686f4u
#define SG_SAVE_UI      0x68728u
#define SG_T_PROF       0x39fb40u
#define SG_T_PROFPTR    0x2fda90u
#define SG_PO_HDR       0x108
#define SG_PO_BOT       0x110
#define SG_PO_TRANS     0x114
#define SG_PO_ZT        0x220
#define SG_PO_THK       0x228
#define SG_PO_UV        0x248
#define SG_PO_EXPO      0x24c
#define SG_PO_EXTRA     0x250
#define SG_PO_WAIT      0x25c
#define SG_PO_LAYER     0x2ac
#define SG_PO_STATE     0x30b
#define SG_PO_FLAG      0x30c
#define SG_PO_START     0x318
#define SG_PO_XSTART    0x338
#define SG_RAMP         0x817d8u
#define SG_RAMP_W1      0xe30d4d00u
#define SG_RAMP_W3      0xe30f5a30u
#define SG_DSP_MUTEX    0x3a1590u       /* SPI transport pthread_mutex_t */
#define SG_DSP_CHAN     0x830acu        /* void spi_chan(unsigned ch): 0 display, 1 fan */
#define SG_DSP_PWM      0x883a8u        /* int pwm_set(int ch, int pct): ch0 UV (SoC pwm0), ch3 fan (link ch1) */
#define SG_DSP_PWM_FREQ 0u              /* 16K fan is FPGA SPI PWM (fixed period) */
#define SG_DSP_PWM_GET  0x883d8u        /* int pwm_get(int ch) */
#define SG_PWM_UV_CH    0
#define SG_PWM_FAN_CH   3
#define SG_MS_FAN_FREQ  0xccu
#define SG_MS_FAN_PWM   0xe0u           /* machine: fan PWM duty 0..255 (read by fan_ctrl) */
#define SG_UV_TEMP      0x2fef84u       /* float UV LED temp degC (0x2fee78 + 0x10c) */
#define SG_MX_UVON      0x81be4u        /* void uv_ctrl(int mode, int pwm): (2, u8 P+0x248) on, (1, 0) off */

static const struct { uint32_t a, w; } fan_sig_target[] = {
    {0x883a8, 0xe3510000}, {0x883ac, 0xba000003}, {0x883b0, 0xe30136b0},
    {0x883d8, 0xe30136b0}, {0x883dc, 0xe340302e}, {0x883e0, 0xe7930180},
    {0x8ae18, 0xe30e3e78}, {0x8ae1c, 0xe340302f}, {0x8ae24, 0xed938a43},
    {0x81bb4, 0xedd37a38}, {0x81bb8, 0xe3a00003}, {0x81bd8, 0xea0019f2},
};

static const struct { uint32_t a, w; } dsp_sig_target[] = {
    {0x830ac, 0xe92d4070}, {0x830b0, 0xe30e5458}, {0x830b4, 0xe340502f},
    {0x883a8, 0xe3510000}, {0x883ac, 0xba000003}, {0x883b0, 0xe30136b0},
    {0x81be4, 0xe3500001}, {0x81be8, 0x9a00000a}, {0x81bec, 0xe3500002},
};
#endif

#endif
