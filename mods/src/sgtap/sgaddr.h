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
#define SG_UISLEEP      0               /* patch_cpu.py not ported to 12K yet */
#define SG_TILT_PORTED  0               /* 12K tilt move sets TMC5130 ramp on every move; sgtilt needs rewrite */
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

#elif defined(SGTAP_TARGET_S4U12K_REVA)
/* ---- Saturn 4 Ultra 12K Rev A (V1.5.3, zhinengpai-3ds006) ---- */
#define SG_BOARD        "12K Rev A V1.5.3"
#define SG_HAS_HEATER   0
#define SG_GAUGE_CS1237 1               /* /dev/cs1237_device (cs1237.ko, 40 Hz, PGA 128), not /dev/ttyS1 */
#define SG_UISLEEP      0
#define SG_TILT_PORTED  0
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

#else
/* ---- Saturn 4 Ultra 16K Rev A (V1.5.9, zhinengpai-3dbs009, default) ---- */
#define SG_BOARD        "16K Rev A V1.5.9"
#define SG_HAS_HEATER   1
#define SG_GAUGE_CS1237 0               /* UART /dev/ttyS1 strain gauge board (~5 Hz) */
#define SG_UISLEEP      1
#define SG_TILT_PORTED  1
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
#endif

#endif
