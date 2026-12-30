/* omega.h — the part of Omega's shared header (github.com/james-fish/schwung-omega, MIT, James Fish)
 * that its kick models use: the model vtable, the instance's model-state region and the param keys.
 * The Schwung host ABI, the groove, performer and sample bank are left out; the sample rate is a variable
 * (Omega fixes it at 44.1 kHz), set by the EFOS core before any model call. */
#ifndef OMEGA_H
#define OMEGA_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "thump_libc.h"

extern float omega_sr;
#define OMEGA_SR        omega_sr
#define OMEGA_MAX_BLOCK 256
#define OMEGA_WT_LEN    2048
#define OMEGA_WT_GUARD  (OMEGA_WT_LEN + 1)

typedef struct bohm_instance bohm_instance_t;

typedef struct {
    const char *name;
    void (*trigger)(bohm_instance_t *inst, int note, int velocity);
    void (*render)(bohm_instance_t *inst, float *out_l, float *out_r, int frames);
    void (*set_param)(bohm_instance_t *inst, const char *key, const char *val);
    void (*set_p2)(bohm_instance_t *inst, const char *key, const char *val);
    int  (*p2_slot_desc)(bohm_instance_t *inst, char *buf, int buf_len);
} kick_model_vtable_t;

struct bohm_instance {
    _Alignas(16) char model_state[4096];
};

#define PK_PITCH      "pitch"
#define PK_LENGTH     "length"
#define PK_SUSTAIN    "sustain"
#define PK_CURVE      "curve"
#define PK_ATTACK     "attack"
#define PK_TRS_DEC    "trs_dec"
#define PK_TRS_TNE    "trs_tne"
#define PK_COLOR      "color"
#define PK_FM_RATIO   "fm_ratio"
#define PK_FM_INDEX   "fm_index"
#define PK_OP2_WAVE   "op2_wave"
#define PK_FX_TYPE    "fx_type"
#define PK_FX_AMT     "fx_amt"
#define PK_FX_TONE      "fx_tone"
#define PK_FILTER_ROUTE "filter_route"
#define PK_FM4_ALGO     "fm4_algo"
#define PK_FM4_OPRATIO  "fm4_opratio"
#define PK_FM4_OPINDEX  "fm4_opindex"
#define PK_FM4_OPAMP    "fm4_opamp"
#define PK_FM4_FEEDBACK "fm4_feedback"
#define PK_FM4_ALGO2    "fm4_algo2"
#define PK_WTR_WAVE      "wtr_wave"
#define PK_WTR_BODYPITCH "wtr_bodypitch"
#define PK_WTR_TRANSDEC  "wtr_transdec"
#define PK_WTR_TRANSCOL  "wtr_transcol"
#define PK_PHY_BEATER   "phy_beater"
#define PK_PHY_SHELL    "phy_shell"
#define PK_PHY_HEADTENS "phy_headtens"
#define PK_PHY_DAMPING  "phy_damping"
#define PK_HRD_SAMPLE "hrd_sample"
#define PK_HRD_MIX    "hrd_mix"
#define PK_HRD_DRIVE  "hrd_drive"
#define PK_HRD_CRUSH  "hrd_crush"
#define PK_DIG_WAVEIDX  "dig_waveidx"
#define PK_DIG_SAMPLE   "dig_sample"
#define PK_DIG_BITDEPTH "dig_bitdepth"
#define PK_DIG_PITCHENV "dig_pitchenv"
#define PK_TRS_TONE  "trs_tone"
#define PK_TRS_TDEC  "trs_tdec"
#define PK_TRS_WTCOL "trs_wtcol"
#define PK_TRS_CURVE "trs_curve"
#define PK_SBD_TONE  "sbd_tone"      /* EFOS: the Plaits 909 model (sbd.c) */
#define PK_SBD_DIRT  "sbd_dirt"
#define PK_SBD_FMDEC "sbd_fmdec"
#define PK_ANA_MORPH  "ana_morph"
#define PK_ANA_SUBLVL "ana_sublvl"
#define PK_ANA_SUBDEC "ana_subdec"
#define PK_ANA_SAMPLE "ana_sample"

/* EFOS: LENGTH as Omega's 50..1500 ms exponential map up to 80 % of the knob, then on to 2 s (Lef 15 nov, like FM-PERC) */
#define OMEGA_LEN_MS(v) ((v) <= 0.8f ? 50.0f * powf(30.0f, (v)) : 759.74f * powf(2000.0f / 759.74f, ((v) - 0.8f) * 5.0f))
#endif
