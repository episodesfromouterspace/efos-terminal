/* EFOS core: sound engine, modulation and sequencer.
 * No hardware code and no memory allocation; the same file builds for
 * WebAssembly (browser), macOS and the Move (Schwung dsp.so).
 * All parameter values are normalised 0..1. */
#ifndef EFS_CORE_H
#define EFS_CORE_H
#include <stdint.h>

#define EFS_TRACKS 8
#define EFS_MAX_BLOCK 128
#define EFS_MAX_STEPS 128
#define EFS_ENGINES 26

/* per-track parameters, same order as the web-app pages */
enum {
    /* MACRO page; FILT = per-track filter: 0 low-pass closed, 0.5 open, 1 high-pass closed */
    EFS_PITCH, EFS_DECAY, EFS_FILT, EFS_SHAPE, EFS_SWEEP, EFS_DRIVE, EFS_NOISE, EFS_LEVEL,
    /* PATTERN page */
    EFS_VRHY, EFS_VPIT, EFS_VSND, EFS_CHANCE, EFS_DENS, EFS_ROT, EFS_LEN, EFS_CDIV,
    /* MOD page: two LFOs and the mod envelope */
    EFS_L1RT, EFS_L1DP, EFS_L2RT, EFS_L2DP, EFS_EATK, EFS_EDCY,
    /* noise layer (no page yet) */
    EFS_NCOLOR,          /* 0..1 -> WHITE, PINK, BROWN, BLACK */
    EFS_BDENS,           /* black noise: pops per second */
    EFS_BRESO,           /* black noise: filter resonance */
    EFS_BFMOD,           /* black noise: how far the filter jumps per pop */
    EFS_BSIZE,           /* black noise: click (0) to plop (1) */
    /* FX layer: two effect slots (type 0..1 -> FILTER DRIVE CRUSH RING RESO DELAY GRAIN) and the feedback send */
    EFS_FX1_TYPE, EFS_FX1_A, EFS_FX1_B, EFS_FX1_C, EFS_FX1_D,
    EFS_FX2_TYPE, EFS_FX2_A, EFS_FX2_B, EFS_FX2_C, EFS_FX2_D,
    EFS_FB_SEND,                              /* SEND A */
    /* modulation: LFO waveforms (0..1 -> SIN TRI SAW+ SAW- SQR S&H RND) and two random LFOs A/B */
    EFS_L1WV, EFS_L2WV,
    EFS_RART, EFS_RADP, EFS_RASL, EFS_RALN,   /* rate, depth, slew, loop length (1..16) */
    EFS_RBRT, EFS_RBDP, EFS_RBSL, EFS_RBLN,
    EFS_RALOOP, EFS_RBLOOP,                   /* 1 = repeat the last LEN values */
    EFS_RV_SEND,                              /* SEND B */
    /* pitch lane */
    EFS_GLIDE,                                /* 0 = jump, 1 = about 1 s to the next note */
    EFS_PMODE,                                /* < 0.5 = A: lane moves every step, else B: lane moves on a trigger */
    EFS_RVOL,                                 /* random accent per step: 0..0.5 = depth (locked), 0.5..1 = full depth, less and less locked */
    EFS_ENGINE,                               /* 0..1 -> FM-PERC, TEX FM, TEX RING, TEX SYNC, TEX SWARM, ACID, DUST, CHORD, MATTER, HANDS, SHARK, HIVE, NEBULA, THUMP, SOPHIE, SNARE, SAMPLE, WAVETABLE, WT DRUM */
    EFS_ATTACK,                               /* Shift + DECAY: 0 = instant .. 1 = 4 s swell (4 s x value squared) */
    EFS_LISTEN,                               /* 0..1 -> 0 off, 1..8 = also play on the own pattern hits of that track */
    EFS_LCHANCE,                              /* Shift + CHANCE: chance of a listened hit (CHANCE is for the own hits) */
    EFS_PRE_A, EFS_PRE_B,                     /* > 0.5: the send is taken before the track LEVEL */
    EFS_PAN,                                  /* Shift + LEVEL: 0 left, 0.5 centre, 1 right (constant power) */
    EFS_STDIV,                                /* the track's stutter LENGTH: 0 = follow the shared LENGTH, else 1/128 .. 1 bar */
    EFS_STAUTO,                               /* AUTO: chance that the track stutters by itself now and then (GLOBAL RANDOM GLITCH) */
    EFS_COLOR,                                /* Shift + FILTER: FM index and feedback (FM-PERC), MORPH (Textuur), F.AMT (ACID, CHORD, SHARK) */
    EFS_EDEPTH,                               /* Shift + MOD knob 6: how far the mod envelope moves linked macros */
    EFS_L1HZ, EFS_L2HZ,                       /* Shift + RATE 1 / 2: 0 = on the clock, else free 0.05..20 Hz */
    EFS_G1TEX, EFS_G1FRZ, EFS_G2TEX, EFS_G2FRZ, /* GRAIN in slot 1 / 2: Shift + DENS = TEXTURE, Shift + MIX = FEEDBACK, FREEZE at the top (> 0.97) */
    EFS_AGATE,                                /* ACID, Shift + DECAY: note length, 0 = 10 %, 0.5 = 50 % of a step, 1 = 100 % */
    EFS_CVOICE, EFS_CCHOR, EFS_CHPF,         /* CHORD: voicing (1 voice, close, open, wide), SHARK: CVOICE = noise level; MATTER: all three */
    EFS_G1POS, EFS_G1REV, EFS_G2POS, EFS_G2REV, /* GRAIN in slot 1 / 2: Shift + SIZE = POSITION, Shift + PITCH = REVERB */
    EFS_CURVE,                                /* envelope shape, for the attack and mirrored for the decay: 0 = slow-start attack and exponential decay,
                                                 0.5 = both linear, 1 = snappy attack and logarithmic decay (full, then a quick fall) */
    EFS_PENV,                                 /* TEX, Shift + SWEEP: each note starts up to 2 octaves higher and falls over the decay */
    EFS_FOLD,                                 /* FM-PERC and TEX, Shift + DRIVE: wavefolder */
    EFS_STIME,                                /* FM-PERC, Shift + SWEEP: how fast the sweep falls, 0 = with the depth (as before), else 5 ms..0.4 s */
    EFS_FOLLOW,                               /* Shift + ROOT on PITCH: 0 off, else (source + 1.5) / 9 = take the note index from that track's pitch lane */
    EFS_FATK,                                 /* CHORD and SHARK, Shift + SWEEP: filter envelope attack, 0..4 s (4 s x value squared); SWEEP = its decay */
    EFS_PWM,                                  /* Shift + TIMBRE: CHORD = PWM, SHARK = WAVE (saw > sharktooth > square > pulse), ACID = WAVE (saw .. square), HIVE = PERC */
    /* the track's own STUTTER (EFS_STDIV is its LENGTH, EFS_STAUTO its AUTO), in the order of the shared ones below (the master repeat's):
       RAMP, the ENV's destination and depth, GLITCH, SNAP, MIX; the LFO's three come after TUNE */
    EFS_ST_RAMP, EFS_ST_EDEST, EFS_ST_EDEPTH, EFS_ST_GLITCH, EFS_ST_SNAP, EFS_ST_MIX,
    EFS_VPRND,                                /* VAR.P: random pitch per hit (RANGE on: a random note of the range) */
    EFS_VDEC,                                 /* VAR.D: random decay per hit, 0.5 = off, left up to 4x shorter, right up to 4x longer */
    EFS_TUNE,                                 /* TUNE: a slow, wandering detune (a howl), 0 = off, 1 = about +-60 cents */
    EFS_ST_LDEPTH, EFS_ST_LSPEED, EFS_ST_LDEST, /* STUTTER LFO: depth, speed (0 = one cycle per repeat, else 1 bar .. 1/64), destination */
    EFS_TATK,                                 /* THUMP: ATTACK, a fade-in over the kick, 0..4 s (4 s x value squared) */
    EFS_GDRIVE,                               /* DRIVE for the engines whose DRIVE knob does something else (DUST, CHORD, MATTER, HIVE, NEBULA) */
    EFS_NFILT,                                /* NEBULA: the track FILTER (its FILTER knob is POS) */
    EFS_CHAMT,                                /* CHORD: CHORUS AMOUNT, 0 = dry .. 1 = the full chorus */
    EFS_CHAOS,                                /* CHAOS of this track (PERFORM knob 1 and the CHAOS pads; SHIFT = all tracks) */
    EFS_SC_SRC, EFS_SC_AMT,                   /* SIDECHAIN: 0 off, else (track + 1.5) / 9 ducks this track; how deep, 0..1 */
    EFS_EQ1_G, EFS_EQ2_G,                     /* DRIVE slot 1 / 2: bell EQ gain after the drive, 0.5 = 0 dB, 0 = -12, 1 = +12 dB */
    EFS_L1PH, EFS_L2PH,                       /* LFO 1 / 2 PHASE (SHIFT + WAVE): 0..1 = 0..360 degrees later in the cycle */
    EFS_SCHOR,                                /* SHARK CHORUS: OFF I II I+II (the J60 chorus; amount = EFS_CHAMT) */
    EFS_SEQ_L, EFS_SEQ_M, EFS_SEQ_F, EFS_SEQ_H, EFS_SCOMP, EFS_BMONO, EFS_BMONO_F, EFS_SSAT, EFS_SCON,   /* CHANNEL STRIP (ENGINE 7/7): EQ low / mid / mid freq / high, COMP, BASS MONO amount / freq, SAT, SAT console (Channel9) */
    /* SAMPLE (ENGINE 2): ALGO START END SLICE INDEX PITCH TUNE MON.L, SHIFT: TIME.M BITS RATE SYNC VAR.I STRETCH DIR IN.G (efs_sample.h) */
    EFS_SM_ALGO, EFS_SM_START, EFS_SM_END, EFS_SM_SLICE, EFS_SM_INDEX, EFS_SM_PITCH, EFS_SM_TUNE, EFS_SM_MON,
    EFS_SM_TIME, EFS_SM_BITS, EFS_SM_RATE, EFS_SM_SYNC, EFS_SM_VARI, EFS_SM_STRETCH, EFS_SM_DIR, EFS_SM_ING,
    EFS_ACID_SLT, EFS_ACID_ACC,               /* ACID (PITCH 2, SHIFT): TIME.S slide time 10..500 ms, AMT.A accent strength 0..2x (Lef 18 nov) */
    EFS_VDCLK,                                /* SHIFT + VAR.D = CLK.D: how often a new random decay comes, (index + 0.5) / 6 -> 1/64 1/32 1/16 1/8 1/4 1 bar (Lef 19 nov) */
    EFS_SC_TIME, EFS_SC_FILT,                 /* SIDECHAIN (Lef 19 nov): TIME 0.5 = follow the source level, below = shorter (dies 1 s..1/64 s after each hit), above = longer (release to 1.5 s); FILT.S 0.5 = off, LP below, HP above, on the detector only */
    EFS_L1OF, EFS_L2OF,                       /* SHIFT + LFO1.A / LFO2.A = OFFSET: 0.5 = swing around the knob, 1 = only above it, 0 = only below (Lef 19 nov) */
    EFS_DECP,                                 /* SHIFT + ENV.P = DEC.P on THUMP, SNARE, SOPHIE: the pitch sweep 4x shorter (0) .. as built (0.5) .. 4x longer (1) (Lef 19 nov) */
    /* WAVETABLE and WAVETABLE DRUM (ENGINE 2, efs_wt.h; Lef 20 nov): table A / B = slot (index + 0.5) / 20, POS 0..1, TUNE.B / TUNE.A +-24 semitones,
       FM (DRUM: X.MOD), RING, MIX.B (A < > B), FB.A, POS.M (B moves A's POS, 0.5 = none), FB.B, X.FB, FINE.B +-1 semitone, SCAN (DRUM: 5 ms .. 2 s) */
    EFS_WT_TA, EFS_WT_PA, EFS_WT_TB, EFS_WT_PB, EFS_WT_TUNEB, EFS_WT_FM, EFS_WT_RING, EFS_WT_MIXB,
    EFS_WT_FBA, EFS_WT_POSM, EFS_WT_FBB, EFS_WT_XFB, EFS_WT_FINE, EFS_WT_SCAN, EFS_WT_TUNEA, EFS_WT_SPARE,
    /* TANK engine (ENGINE 2, efs_tank.h; Lef 20 nov): EXCITE (ping < > clock noise), RESO.1, HARM, RESO.2, PAR>SER, MODE (L-B-H), GRIT, FDBK;
       SHIFT: VOICES, DETUNE, FM, AM, CORR (-B .. off .. -B+LH), FB.HZ */
    EFS_TK_EXC, EFS_TK_RES1, EFS_TK_HARM, EFS_TK_RES2, EFS_TK_PAR, EFS_TK_MODE, EFS_TK_GRIT, EFS_TK_FB,
    EFS_TK_VOICES, EFS_TK_DET, EFS_TK_FM, EFS_TK_AM, EFS_TK_CORR, EFS_TK_FBHZ,
    EFS_TK_ENV,                               /* TANK: the filter envelope, 0.5 = off, above = each hit sweeps up, below = down, up to 4 octaves (Lef 22 nov) */
    /* WAVETABLE / WT DRUM page WARP (Lef 22 nov; after gin WTOscillator, BSD-3, via TinyHouse): per layer A then B: SYNC (hard sync, slave 0..+36 semitones),
       BEND (phase distortion, 0.5 = none), FORM (formant 1..5x), FOLD, ASYM; then UNISON: VOICES (index + 0.5) / 4 -> 1..4, DETUNE */
    EFS_WT_SYNA, EFS_WT_BNDA, EFS_WT_FRMA, EFS_WT_FLDA, EFS_WT_ASYA,
    EFS_WT_SYNB, EFS_WT_BNDB, EFS_WT_FRMB, EFS_WT_FLDB, EFS_WT_ASYB,
    EFS_WT_UNIV, EFS_WT_UNID,
    EFS_WT_OTUNE, EFS_WT_OFINE,               /* page OSC (Lef 22 nov): TUNE.O both layers, 0.6 = 0, down to -36 semitones at 0, up to +24 at 1, stepless; FINE.O +-1 semitone */
    /* LFO 3 (MOD 3 knobs 5-8, Lef 22 nov): RATE, AMOUNT, WAVE, FREE HZ (0 = on the clock), PHASE, OFFSET, as LFO 1 / 2; route / mdest source 5 */
    EFS_L3RT, EFS_L3DP, EFS_L3WV, EFS_L3HZ, EFS_L3PH, EFS_L3OF,
    EFS_LK_GLIDE, EFS_LK_HOLD,                /* TRIGGERS 2 (Lef 22 nov): PLOCK.G = P-locked knobs glide to the next step's value over the last 0..1 of a step;
                                                 a P-lock lasts until the next trigger (a trigger without a lock = the knob); PLOCK.H (> 0.5) = until the next P-lock */
    EFS_LMODE,                                /* LIST.M (Lef 24 nov): < 0.5 POST = a listener follows only the source's own hits that pass its DENS and PROB (muted or not);
                                                 >= 0.5 PRE = every pattern step of the source */
    /* SID (Lef 24 nov, efs_sid.h): SUSTN, PWM (a slow sweep on PW), SUB (OFF, -1, -2 octaves), FILT.M (LP BP HP NOTCH), CHIP (6581 / 8580),
       HOLD (the gate stays open until the next note), ARP (OFF UP DOWN UP/DN RND), RATE (1/16 1/32 1/64 50 HZ), OCT (-3 .. +3) */
    EFS_SID_SUS, EFS_SID_PWM, EFS_SID_SUB, EFS_SID_FMODE, EFS_SID_CHIP, EFS_SID_HOLD, EFS_SID_ARP, EFS_SID_RATE, EFS_SID_OCT,
    EFS_SID_REL,                              /* SID RELEASE (Lef 25 nov), the chip's 16 release times; before, the release followed DECAY */
    /* J60 DCO page (Lef 26 nov, after the Juno-60 panel): WAVE (SAW PULSE SAW+PUL), NOISE level, HPF (4 steps), VIB depth, VIB.R rate, VIB.D delay,
       DRIFT (analog: slow pitch wander per voice), F.KEY (filter keyboard follow) */
    EFS_J6_WAVE, EFS_J6_NOISE, EFS_J6_HPF, EFS_J6_VIB, EFS_J6_VIBR, EFS_J6_VIBD, EFS_J6_DRIFT, EFS_J6_FKEY,
    EFS_SM_RGN,                               /* SAMPLE IN.GN (SHIFT + ALGO): the input gain into the recording and the monitor, -24 .. +24 dB, 0.5 = 0 dB (Lef 26 nov) */
    EFS_KEYM,                                 /* the track's scale as 12 pitch classes (C = bit 0) / 4096, for AUTOTUNE and the VOCODER (Lef 3 dec) */
    EFS_SM_FIT,                               /* SAMPLE FIT (Lef 5 dec): >= 0.5 = the slice is stretched to last exactly the track length (steps x clock), 25 .. 1600 % */
    EFS_HOLD,                                 /* HOLD (Lef 4 dec): time at full level between the attack and the decay, 8 s x knob cubed, fully open = ALL (until the sound ends) */
    EFS_L4RT, EFS_L4DP, EFS_L4WV, EFS_L4HZ, EFS_L4PH, EFS_L4OF,   /* LFO4: like LFO3 */
    EFS_E2ATK, EFS_E2DCY, EFS_E2DEPTH,       /* ENV2: a second mod envelope, like ENV */
    EFS_HN_MIX, EFS_HN_TYPE, EFS_HN_ATK, EFS_HN_DEC,   /* HANDS noise layer (Lef 6 dec): MIX, TYPE (WHITE PINK BROWN BLACK), ATTACK, DECAY */
    EFS_NZ_TYPE, EFS_NZ_VAR, EFS_NZ_DENS, EFS_NZ_SIZE, EFS_NZ_RATE, EFS_NZ_COL, EFS_NZ_TUNE,   /* NOISE engine (Lef 6 dec, efs_noise.h): TYPE.N 12 types, VAR.N 3 variations, DENS, SIZE, RATE, COLOR, TUNE */
    EFS_NZ_FTYP, EFS_NZ_CUT, EFS_NZ_RES, EFS_NZ_MORPH, EFS_NZ_FDRV, EFS_NZ_FENV, EFS_NZ_FMIX,   /* its multimode filter: model (SVF STEINER MS20 WASP POLIVOKS), cutoff, resonance, LP BP HP NOTCH, drive, envelope, mix */
    EFS_NZ_QFRQ, EFS_NZ_QQ, EFS_NZ_QRAD, EFS_NZ_QSHP, EFS_NZ_QIN, EFS_NZ_QENV, EFS_NZ_QMIX,   /* its QPAS-style filter: frequency, Q, RADIATE, shape LP BP HP SMILE, input gain, envelope, mix */
    EFS_S1_SAW, EFS_S1_PUL, EFS_S1_SUB, EFS_S1_NOI, EFS_S1_PW, EFS_S1_PWM, EFS_S1_PWS, EFS_S1_SUBM,   /* 101 engine (Lef 6 dec, efs_s101.h): mixer, pulse width and its source, sub mode */
    EFS_S1_SUS, EFS_S1_REL, EFS_S1_FENV, EFS_S1_KEYF, EFS_S1_LRT, EFS_S1_LWV, EFS_S1_LPIT, EFS_S1_LFLT,   /* sustain, release, filter envelope, key follow, LFO rate / wave / pitch / filter */
    EFS_S1_ARP, EFS_S1_RATE, EFS_S1_OCT, EFS_S1_HOLD,
    EFS_HN_FLT,                               /* HANDS noise layer filter (Lef 6 dec): left low-pass, middle off, right high-pass */
    EFS_M2_BASE, EFS_M2_LAST = EFS_M2_BASE + 29,   /* MS-20 engine (Lef 9 dec, efs_korg.h): 30 params, M2_* order */
    EFS_K6_BASE, EFS_K6_LAST = EFS_K6_BASE + 22,   /* POLYSIX engine: 23 params, K6_* order */
    EFS_DENM,                                 /* TRIG.D (Lef 10 dec): a mod destination only. 1 = every step plays; lower = the steps of lower priority (efs_set_prio) drop out, read once per loop */
    EFS_ROTM,                                 /* TRIG.R: a mod destination only. 0.5 = no shift; the pattern is read shifted right (above) or left (below) by up to a whole loop, read once per loop */
    EFS_ARP, EFS_ARP_RATE, EFS_ARP_OCT, EFS_ARP_GATE, EFS_ARP_VAR, EFS_ARP_SWING, EFS_ARP_HOLD, EFS_ARP_SRC,   /* PITCH 3 (Lef 10 dec), every engine but the four with their own ARP: mode (OFF UP DOWN UP/DN RND ORDER), rate (8 steps), octaves (1-4), gate, variation, swing, hold, source (chord or scale / the pitch lane) */
    EFS_GB_POS, EFS_GB_SIZE, EFS_GB_DENS, EFS_GB_HEADS, EFS_GB_SPREAD, EFS_GB_TEXT, EFS_GB_REV, EFS_GB_PSPR, EFS_GB_JIT, EFS_GB_FRZ,   /* GRAINBRAIN (Lef 10 dec, efs_grain.h): POS, SIZE, DENS, HEADS 1-4, SPREAD, TEXT (grain window), REVERB, P.SPRD (random pitch per grain), JITTER (position), FREEZE */
    EFS_SM_RUN,                               /* SAMPLE SLC.M (Lef 15 dec): < 0.5 = SLICE (a hit plays only its slice), >= 0.5 = ENV (the sound runs on past the slice end into the next slices while the envelope lasts; FWD only) */
    EFS_SH_FILT, EFS_SH_RES, EFS_FB_AMT, EFS_FB_TON,     /* drum engines, ENGINE 3 (Lef 15 dec): FILTER (the track filter, 0.5 = open; THUMP), RESO of the track filter (0 = as before, 0.3 Q), FB.AUX (the track output back into itself through a soft clip, 0 = off), FB.TON (tone in that loop, 0.5 = flat) */
    EFS_UF_ATK, EFS_UF_DEC, EFS_UF_SUS, EFS_UF_REL, EFS_UF_CRV, EFS_UF_AMT,   /* the universal filter envelope on ENV 5-8 (Lef 17 dec): attack and decay 4 s x knob squared, sustain, release 4 s x knob squared, CURVE of its own, AMOUNT (0.5 = none, right opens the track FILTER, left closes it); the engines with a filter of their own keep theirs */
    EFS_PARAM_COUNT
};

/* global parameters: PERFORM pages, send slots A and B, master compressor; SWING delays every second 16th, up to 75 % */
enum {
    EFS_G_CHAOS, EFS_G_DENS, EFS_G_FILTER, EFS_G_SWING, EFS_G_DELAY, EFS_G_COMP, EFS_G_FDBK,
    /* send slots: TYPE 0..1 -> REVERB DELAY TAPE BBD PHASER FLANGER CHORUS LOOP GRAIN, four type knobs, RETURN */
    EFS_G_SA_TYPE, EFS_G_SA_P1, EFS_G_SA_P2, EFS_G_SA_P3, EFS_G_SA_P4, EFS_G_SA_RET,
    EFS_G_SB_TYPE, EFS_G_SB_P1, EFS_G_SB_P2, EFS_G_SB_P3, EFS_G_SB_P4, EFS_G_SB_RET,
    /* master bus compressor: TYPE 0..1 -> GLUE PUNCH SMASH; make-up gain is automatic */
    EFS_G_C_TYPE, EFS_G_C_THR, EFS_G_C_RATIO, EFS_G_C_ATK, EFS_G_C_REL, EFS_G_C_SAT, EFS_G_C_MIX,
    /* stutter, shared by all track stutters and the master repeat:
       LENGTH 0..1 -> 1/128 1/64 1/32 1/16 1/8T 1/8 3/16 1/4 1/2 1 bar; RAMP: the repeats get shorter; GLITCH: reverse, halve, skip;
       ENV (one-shot over each repeat) and LFO (restarts with the stutter): depth and a destination each,
       DEST -> LP OPEN, LP CLOSE, HP OPEN, BP SWEEP, PITCH DOWN, PITCH UP, VOLUME, PAN; SNAP: how tight a repeat strikes and dies */
    EFS_G_ST_LEN, EFS_G_ST_RAMP, EFS_G_ST_EDEST, EFS_G_ST_EDEPTH, EFS_G_ST_GLITCH, EFS_G_ST_SNAP, EFS_G_ST_MIX,
    EFS_G_MCHANCE,                            /* Shift + DENS on PERFORM: master chance, every hit of every track (1 = all play) */
    EFS_G_SA_FILT, EFS_G_SB_FILT,             /* TAPE, Shift + FDBK: FILTER on the repeats, left low-pass, right high-pass, middle open */
    EFS_G_ST_LDEPTH, EFS_G_ST_LSPEED, EFS_G_ST_LDEST, /* the master repeat's STUTTER LFO */
    EFS_G_ST_RISE, EFS_G_ST_SWEEP,            /* TRIGGERS row 3, while a REPEAT pad is held: RISE = fade in from silence over 1/4 1/2 1 2 bars,
                                                 SWEEP = the LFO DEST 0 -> full over 1/2 1 2 4 bars; value * 4 = 0 off, 1..4 */
    EFS_G_C_MKUP,                             /* COMP MAKE-UP (PERFORM 5/7 knob 7): 0 = AUTO (loudness matched), else 0..+24 dB by hand (Lef 18 nov) */
    EFS_G_COUNT
};

void  efs_init(float sample_rate);
void  efs_render(int frames);                 /* frames <= EFS_MAX_BLOCK */
void  efs_prof_set(int on); unsigned long long efs_prof_get(int i), efs_prof_blocks(void), efs_prof_freq(void);   /* MONITOR: time per track and master */
float *efs_out_l(void);
float *efs_out_r(void);

void  efs_set_param(int track, int param, float value);
void  efs_set_global(int param, float value);
/* modulation sources per macro, bit 0..7 = LFO1 LFO2 ENV RND-A RND-B LFO3 LFO4 ENV2.
   LFO and random rates are tempo-synced: 0..1 -> PAT (one pattern) 8 4 2 bars, 1/1 1/2 1/4 1/8 1/16 1/32 1/64 1/128 1/256;
   a free LFO (EFS_L1HZ / EFS_L2HZ > 0) runs at 0.05..100 Hz */
#define EFS_RATES 13
void  efs_set_route(int track, int macro, int mask);
/* a source (0..7 as above) on one param beyond the 8 macros, or on EFS_MD_TUNE (a stepless pitch offset, +-12 semitones at full depth); -1 = none */
#define EFS_MD_TUNE 1000
#define EFS_MD_REC 1001                     /* SAMPLE: each new cycle of the source (LFO, RND) or each new ENV starts a recording */
void  efs_set_mdest(int track, int src, int param);
void  efs_micro_clear(int track);                     /* TURING+: delay and velocity of every step back to none */
void  efs_micro_set(int track, int step, int delay, int vel);   /* delay in hundredths of a step, velocity 1..127 */
void  efs_live_hit(int track, float vel, float quantize);       /* a live hit: sounds now, is written into the loop where it was played */
double efs_bar_eta(void);                            /* samples until the next bar line, -1 when stopped */
int   efs_live_get(int i);                           /* 0 counter, 1 track, 2 step, 3 delay, 4 velocity of the last live hit */
void  efs_set_loop_lock(int track, int on);   /* LOOP LOCK: the next passes repeat the draws of the last one */
void  efs_set_prio(int track, int step, int rank);   /* TRIG.D: 0 = the step that stays longest; the app sends the rank of every step that is on */
void  efs_reseed(int track, int which);      /* new random values for RND-A (0) or RND-B (1) */
void  efs_set_mute(int track, int mute);
/* ACID: steps (bit = pattern step) that slide into the next hit and steps with an accent */
void  efs_set_chord(int track, int step, float third, float fifth);   /* CHORD: semitones above the root for a pitch-lane step */
/* REC (motion): up to 16 lanes per track, each locks one param per step (64 steps). A lane's param plays its step value,
   or the normal value (the last efs_set_param) on a step without one. param -1 turns the lane off; value < 0 = no lock.
   The global lanes do the same for global params, on the master clock, repeating every efs_glock_len steps (1..256) */
void  efs_lock_lane(int track, int lane, int param);
void  efs_lock_step(int track, int lane, int step, float value);
void  efs_glock_len(int steps);
void  efs_glock_lane(int lane, int param);
void  efs_glock_step(int lane, int step, float value);
void  efs_set_acid(int track, uint32_t s0, uint32_t s1, uint32_t s2, uint32_t s3, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3);
void  efs_trigger(int track, float velocity);
void  efs_preview(int track, float velocity);
void  efs_preview_step(int track, int step);   /* a held step + PLAY: one hit with that step's P-locks, note and velocity */   /* the green PLAY pad on ENGINE: one hit on the ROOT note */

/* pitch lane: per track up to 64 notes in semitones (fractions allowed, for microtonal scales),
   added to the PITCH macro on each trigger. Its length is independent of the trigger lane. */
void  efs_set_note(int track, int index, float semitones);
void  efs_set_scale_notes(int track, int count);         /* RANGE on: how many scale notes follow (0 = pitch is free) */
void  efs_scale_note(int track, int index, float semitones);
void  efs_set_pitch_length(int track, int len); /* 1..64 */
int   efs_pitch_pos(int track);

/* sequencer */
void  efs_set_bpm(float bpm);
void  efs_set_volume(float v);
void  efs_play(int on);                     /* ignored while an external MIDI clock leads */
void  efs_midi_rt(int status);              /* MIDI realtime in: 0xF8 clock, 0xFA start, 0xFB continue, 0xFC stop */
void  efs_clock_follow(int on);              /* 1 = follow an incoming MIDI clock (default), 0 = ignore it */
int   efs_clock_state(void);                 /* bit 0: a MIDI clock leads, bit 1: playing */
float efs_bpm_now(void);                     /* the tempo playing now (the clock's while it leads) */
void  efs_set_steps(int track, uint32_t w0, uint32_t w1, uint32_t w2, uint32_t w3);   /* 128 steps, 32 per word */
void  efs_set_cond(int track, int step, int cond);   /* TRIG CONDITIONS: 0 none, codes in efs_core.c */
void  efs_set_fill(int mask);                        /* FILL held: one bit per track */
void  efs_set_oto(int mask, int n, const int *cells); /* OTOMAT: the tracks that follow it, and its cells (x * 32 + y * 4 + dir) */
int   efs_oto_cell(int i);                           /* OTOMAT: cell i as it moves now, -1 past the last */
void  efs_set_last(int on);                          /* LAST: the bar before a preset change */
void  efs_set_ghost(int track, uint32_t w0, uint32_t w1, uint32_t w2, uint32_t w3);   /* VAR.2: the added steps, played as ghost notes */
void  efs_set_length(int track, int len);    /* 1..64 */
int   efs_track_pos(int track);              /* current step, -1 when stopped */
int   efs_track_loops(int track);            /* counts pattern wraps */
int   efs_global_pos(void);                  /* 16th notes since play */

/* generators (pure functions; result read with efs_gen_lo / efs_gen_hi; up to 64 steps, the UI makes longer ones itself) */
void     efs_euclid(int pulses, int steps, int rotation);
uint32_t efs_gen_lo(void);
uint32_t efs_gen_hi(void);

/* stutter: hold = on; starts on the next 16th. Master repeat pads 0..7 = 1/32 1/16 1/8 3/16 1/4 1/2 1 bar REVERSE, -1 = off */
void  efs_stutter(int track, int on);
void  efs_repeat(int pad);
void  efs_rpt(int t, int steps);           /* RPT: loop the last steps of track t as heard, 0 = off */
int   efs_fx_now(int track);                /* slot types sounding now: slot 1 x 64 + slot 2 */
float efs_fx_bench(int type, int n);        /* MENU > VERSION: run one effect on n samples (private slot), for timing */
void  efs_sweep_restart(void);              /* RISE / SWEEP from the start again on every held REPEAT (a row 3 pad while holding) */
void  efs_repeat_track(int t, int pad);   /* REPEAT on one track's stutter: pad 0..7 as efs_repeat, -1 = off */
/* CAP: 4, 8 or 16 = from the next bar loop the last that many bars of every track's hits (notes and velocity as they
   were, the sound stays live); 0 = back to the sequencer on the next bar */
void  efs_clear(void);                     /* INIT: silence every effect tail, stutter, send and CAP at once */
void  efs_master_len(int steps);            /* MASTER LENGTH in 16ths, 0 = off: every track starts again on this grid */
void  efs_cap(int bars);
void  efs_cap_evo(int on, int in, int am);   /* EVOLVE on, EVO.IN, EVO.AM: the CAP loop evolves itself */
int   efs_hits(void);                         /* bit per track that played a sequencer hit since the last call */

float  efs_comp_gr(void);
float  efs_track_peak(int track);          /* one track's peak since the last call (clip warning) */
float  efs_out_peak(void);                  /* OUT meter: output peak since the last call, before the ceiling */
/* SAMPLE: the audio input of this block (stereo interleaved int16, before efs_render), REC on / off, recording tracks (bits) */
void  efs_input(const int16_t *lr, int frames);
void  efs_sample_rec(int track, int on);
void  efs_sample_src(int master);   /* SAMPLE record source: 0 = the audio input, 1 = the master (the block before; the recording track is silent meanwhile) */
int   efs_sample_state(void);
void  efs_sample_preview(int track, int on);                    /* PLAY: the whole buffer once */
void  efs_sample_grec(int on);                                   /* the Sample button: the GENERAL buffer, record on / off */
void  efs_sample_gtake(int track);                               /* the newest take of the GENERAL buffer into a SAMPLE track */
int   efs_sample_gstate(void);                                   /* take number x 4, +1 recording, +2 a take is there */
void  efs_sample_guard(int on);                                  /* the speaker is on: no MIC monitor */
void  efs_sample_wave(int track, int *info, uint8_t *pk128);     /* the screen: state, progress, 128 peaks */
void  efs_sample_load_begin(int track, int len, int div);       /* a sound from a WAV (the Move's UI reads the file): */
void  efs_sample_load_data(int off, const int16_t *x, int n);   /*   samples into the spare buffer */
/* WAVETABLE: the Move's UI reads a table (frames of 2048) and sends it into a slot (4..19) at frame off of the pool (0..1023) */
void  efs_wt_load_begin(int slot, int frames, int off);
void  efs_wt_load_data(int pos, const int16_t *x, int n);
void  efs_wt_load_end(void);
void  efs_wt_clear(int slot);
void  efs_sample_load_commit(void);                              /*   the spare becomes the track's buffer */
void  efs_sample_info(int track, int *o4);                       /* length, RATE divider, version, recording */
const int16_t *efs_sample_data(int track);              /* track 8 = the Sample-button take */
int   efs_sample_glen(void);                               /* its length, 0 while it records */
/* RADIO (Move only): this block of the stream (mono, 44.1 kHz); is a SAMPLE track on ALGO RADIO */
void  efs_radio_input(const float *x, int frames);
int   efs_radio_wanted(void);                /* deepest gain reduction (dB, <= 0) since the last call */
#endif
