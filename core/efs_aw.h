/* EFOS GRID FX LIBRARY: eight Airwindows effects by Chris Johnson (MIT license, github.com/airwindows/airwindows,
 * plugins/LinuxVST/src): ADClip8, Density2, Tube2, Spiral2, Fracture2, ToTape8, Pressure5, Huge.
 * Ported unchanged, one channel (the track effect slots are mono), except: no 32-bit dither and no denormal noise,
 * the parameters are set once per block (Fracture2 does not glide them inside the block), and ToTape8's flutter
 * compares its next speed with its own sweep (in stereo it looks at the other channel's).
 * Included once by efs_fx.h. No allocation, no libc. */
#ifndef EFS_AW_H
#define EFS_AW_H

/* ---------- double math without libc ---------- */
#define AW_PI 3.14159265358979323846
#define AW_PI_2 1.57079632679489661923
static inline double aw_fabs(double x) { return x < 0.0 ? -x : x; }
static inline double aw_floor(double x) {
    if (x > 9.0e15 || x < -9.0e15) return x;
    long long i = (long long)x; double f = (double)i; return f > x ? f - 1.0 : f;
}
static inline double aw_sqrt(double x) { return __builtin_sqrt(x); }
static inline double aw_sin(double x) {
    if (!(x < 1e15 && x > -1e15)) x = x == x ? 0.7 : 0.0;   /* huge (Fracture2 at full drive) or NaN: something in -1..1 */
    double t = x * (1.0 / (2.0 * AW_PI)); t -= aw_floor(t + 0.5);   /* -0.5..0.5 cycles */
    if (t > 0.25) t = 0.5 - t; else if (t < -0.25) t = -0.5 - t;
    double z = t * (2.0 * AW_PI), z2 = z * z;
    return z * (1.0 + z2 * (-1.0 / 6 + z2 * (1.0 / 120 + z2 * (-1.0 / 5040 + z2 * (1.0 / 362880 + z2 * (-1.0 / 39916800 + z2 * (1.0 / 6227020800.0)))))));
}
static inline double aw_cos(double x) { return aw_sin(x + AW_PI_2); }
static inline double aw_log2(double x) {                  /* x > 0 */
    union { double d; long long i; } u; u.d = x;
    long long e = ((u.i >> 52) & 2047) - 1023;
    u.i = (u.i & 0x000FFFFFFFFFFFFFLL) | 0x3FF0000000000000LL;   /* 1..2 */
    double m = u.d; if (m > 1.41421356237) { m *= 0.5; e++; }
    double s = (m - 1.0) / (m + 1.0), s2 = s * s;              /* ln m = 2 atanh s */
    double ln = 2.0 * s * (1.0 + s2 * (1.0 / 3 + s2 * (1.0 / 5 + s2 * (1.0 / 7 + s2 * (1.0 / 9 + s2 * (1.0 / 11 + s2 * (1.0 / 13)))))));
    return (double)e + ln * 1.44269504088896340736;
}
static inline double aw_exp2(double x) {
    if (x > 1000.0) x = 1000.0; if (x < -1000.0) x = -1000.0;
    double fl = aw_floor(x), f = (x - fl) * 0.69314718055994530942;
    double p = 1.0 + f * (1.0 + f * (0.5 + f * (1.0 / 6 + f * (1.0 / 24 + f * (1.0 / 120 + f * (1.0 / 720 + f * (1.0 / 5040 + f * (1.0 / 40320))))))));
    union { double d; long long i; } u; u.i = ((long long)fl + 1023) << 52;
    return p * u.d;
}
static inline double aw_pow(double x, double y) { return x <= 0.0 ? 0.0 : aw_exp2(y * aw_log2(x)); }
static inline double aw_log(double x) { return aw_log2(x) * 0.69314718055994530942; }
static inline double aw_tan(double x) { return aw_sin(x) / aw_cos(x); }

/* ---------- ADClip8 (MAXIM): BOOST, CEIL, MODE ---------- */
typedef struct { double last[8], inter[17][8]; char wasPos[8], wasNeg[8]; double inputGain, ceiling; int mode, stages, spacing; } AwClip;
static void aw_clip_set(AwClip *s, double A, double B, double C, double sr) {
    double overallscale = sr / 44100.0;
    int spacing = (int)aw_floor(overallscale); if (spacing < 1) spacing = 1; if (spacing > 16) spacing = 16;
    double inputGain = aw_pow(10.0, (A * 18.0) / 20.0);
    s->ceiling = (1.0 + (B * 0.23594733)) * 0.5;
    s->mode = (int)(C * 7.999) + 1;
    int stageSetting = s->mode - 2; if (stageSetting < 1) stageSetting = 1;
    s->inputGain = ((inputGain - 1.0) / stageSetting) + 1.0;
    s->stages = stageSetting; s->spacing = spacing;
}
static inline double aw_clip_tick(AwClip *s, double inputSample) {
    double overshoot = 0.0; int spacing = s->spacing;
    inputSample *= 1.618033988749894;
    for (int stage = 0; stage < s->stages; stage++) {
        if (s->inputGain != 1.0) inputSample *= s->inputGain;
        if (stage == 0) { overshoot = aw_fabs(inputSample) - 1.618033988749894; if (overshoot < 0.0) overshoot = 0.0; }
        if (inputSample > 4.0) inputSample = 4.0; if (inputSample < -4.0) inputSample = -4.0;
        if (inputSample - s->last[stage] > 0.618033988749894) inputSample = s->last[stage] + 0.618033988749894;
        if (inputSample - s->last[stage] < -0.618033988749894) inputSample = s->last[stage] - 0.618033988749894;
        if (s->wasPos[stage]) {
            if (inputSample < s->last[stage]) s->last[stage] = 1.0 + (inputSample * 0.381966011250105);
            else s->last[stage] = 0.618033988749894 + (s->last[stage] * 0.618033988749894);
        } s->wasPos[stage] = 0;
        if (inputSample > 1.618033988749894) { s->wasPos[stage] = 1; inputSample = 1.0 + (s->last[stage] * 0.381966011250105); }
        if (s->wasNeg[stage]) {
            if (inputSample > s->last[stage]) s->last[stage] = -1.0 + (inputSample * 0.381966011250105);
            else s->last[stage] = -0.618033988749894 + (s->last[stage] * 0.618033988749894);
        } s->wasNeg[stage] = 0;
        if (inputSample < -1.618033988749894) { s->wasNeg[stage] = 1; inputSample = -1.0 + (s->last[stage] * 0.381966011250105); }
        s->inter[spacing][stage] = inputSample;
        inputSample = s->last[stage];
        for (int x = spacing; x > 0; x--) s->inter[x - 1][stage] = s->inter[x][stage];
        s->last[stage] = s->inter[0][stage];
    }
    if (s->mode == 2) inputSample /= s->inputGain;      /* Gain Match */
    else if (s->mode == 3) inputSample = overshoot;     /* Clip Only */
    return inputSample * s->ceiling;
}

/* ---------- Density2 (DENSE): DENS, HPF, OUT (+ the slot MIX) ---------- */
typedef struct { double ataA, ataB, ataC, lastDiff, iirA, iirB, l1, l2, l3; double density, out, iirAmount, output; } AwDens;
static void aw_dens_set(AwDens *s, double A, double B, double C, double sr) {
    double overallscale = sr / 44100.0;
    double density = (A * 5.0) - 1.0, out = aw_fabs(density);
    while (out > 1.0) out = out - 1.0;
    s->density = density * aw_fabs(density); s->out = out;
    s->iirAmount = (B * B * B) / overallscale; s->output = C;
}
static inline double aw_dens_shape(double x, double density, double out) {
    double br, count = density;
    while (count > 1.0) {
        br = aw_fabs(x) * 1.57079633; if (br > 1.57079633) br = 1.57079633;
        br = aw_sin(br); x = x > 0.0 ? br : -br;
        count = count - 1.0;
    }
    br = aw_fabs(x) * 1.57079633; if (br > 1.57079633) br = 1.57079633;
    br = density > 0 ? aw_sin(br) : 1 - aw_cos(br);
    return x > 0 ? (x * (1.0 - out)) + (br * out) : (x * (1.0 - out)) - (br * out);
}
static inline double aw_dens_tick(AwDens *s, double inputSample) {
    double drySample = inputSample, ia = s->iirAmount;
    double halfway = (inputSample + s->l1 + ((-s->l2 + s->l3) * 0.0414213562373095048801688)) / 2.0, halfDry = halfway;
    s->l3 = s->l2; s->l2 = s->l1; s->l1 = inputSample;
    s->iirB = (s->iirB * (1.0 - ia)) + (halfway * ia); halfway -= s->iirB;
    halfway = aw_dens_shape(halfway, s->density, s->out);
    s->ataC = halfway - halfDry;
    s->ataA *= 0.915965594177219015; s->ataB *= 0.915965594177219015;
    s->ataB += s->ataC; s->ataA -= s->ataC; s->ataC = s->ataB;
    double halfDiff = s->ataC * 0.915965594177219015;
    s->iirA = (s->iirA * (1.0 - ia)) + (inputSample * ia); inputSample -= s->iirA;
    inputSample = aw_dens_shape(inputSample, s->density, s->out);
    s->ataC = inputSample - drySample;
    s->ataA *= 0.915965594177219015; s->ataB *= 0.915965594177219015;
    s->ataA += s->ataC; s->ataB -= s->ataC; s->ataC = s->ataA;
    double diff = s->ataC * 0.915965594177219015;
    inputSample = drySample + ((diff + halfDiff + s->lastDiff) / 1.187);
    s->lastDiff = diff / 2.0;
    return inputSample * s->output;
}

/* ---------- Tube2 (TUBE): INPUT, TUBE ---------- */
typedef struct { double pA, pC, pE; double inputPad, asymPad, gainscaling, outputscaling, overallscale; int powerfactor; } AwTube;
static void aw_tube_set(AwTube *s, double A, double B, double sr) {
    s->overallscale = sr / 44100.0;
    s->inputPad = A;
    double iterations = 1.0 - B;
    s->powerfactor = (int)((9.0 * iterations) + 1);
    s->asymPad = (double)s->powerfactor;
    s->gainscaling = 1.0 / (double)(s->powerfactor + 1);
    s->outputscaling = 1.0 + (1.0 / (double)(s->powerfactor));
}
static inline double aw_tube_tick(AwTube *s, double inputSample) {
    if (s->inputPad < 1.0) inputSample *= s->inputPad;
    if (s->overallscale > 1.9) { double st = inputSample; inputSample += s->pA; s->pA = st; inputSample *= 0.5; }
    if (inputSample > 1.0) inputSample = 1.0; if (inputSample < -1.0) inputSample = -1.0;
    inputSample /= s->asymPad;
    double sharpen = -inputSample;
    if (sharpen > 0.0) sharpen = 1.0 + aw_sqrt(sharpen); else sharpen = 1.0 - aw_sqrt(-sharpen);
    inputSample -= inputSample * aw_fabs(inputSample) * sharpen * 0.25;
    inputSample *= s->asymPad;
    double factor = inputSample;
    for (int x = 0; x < s->powerfactor; x++) factor *= inputSample;
    if ((s->powerfactor % 2 == 1) && (inputSample != 0.0)) factor = (factor / inputSample) * aw_fabs(inputSample);
    factor *= s->gainscaling;
    inputSample -= factor;
    inputSample *= s->outputscaling;
    if (s->overallscale > 1.9) { double st = inputSample; inputSample += s->pC; s->pC = st; inputSample *= 0.5; }
    double slew = s->pE - inputSample;
    if (s->overallscale > 1.9) { double st = inputSample; inputSample += s->pE; s->pE = st; inputSample *= 0.5; }
    else s->pE = inputSample;
    if (slew > 0.0) slew = 1.0 + (aw_sqrt(slew) * 0.5); else slew = 1.0 - (aw_sqrt(-slew) * 0.5);
    inputSample -= inputSample * aw_fabs(inputSample) * slew * s->gainscaling;
    if (inputSample > 0.52) inputSample = 0.52; if (inputSample < -0.52) inputSample = -0.52;
    return inputSample * 1.923076923076923;
}

/* ---------- Spiral2 (SPIRAL): INPUT, HPF, PRES ---------- */
typedef struct { double iirA, iirB, prev; int flip; double gain, iirAmount, presence; } AwSpiral;
static void aw_spiral_set(AwSpiral *s, double A, double B, double C, double sr) {
    double overallscale = sr / 44100.0;
    s->gain = (A * 2.0) * (A * 2.0);
    s->iirAmount = (B * B * B) / overallscale;
    s->presence = C;
}
static inline double aw_spiral_tick(AwSpiral *s, double inputSample) {
    double drySample = inputSample, ia = s->iirAmount;
    if (s->gain != 1.0) { inputSample *= s->gain; s->prev *= s->gain; }
    if (s->flip) { s->iirA = (s->iirA * (1 - ia)) + (inputSample * ia); inputSample -= s->iirA; }
    else { s->iirB = (s->iirB * (1 - ia)) + (inputSample * ia); inputSample -= s->iirB; }
    double pres = aw_sin(inputSample * aw_fabs(s->prev)) / ((s->prev == 0.0) ? 1 : aw_fabs(s->prev));
    inputSample = aw_sin(inputSample * aw_fabs(inputSample)) / ((aw_fabs(inputSample) == 0.0) ? 1 : aw_fabs(inputSample));
    if (s->presence > 0.0) inputSample = (inputSample * (1.0 - s->presence)) + (pres * s->presence);
    s->prev = drySample;
    s->flip = !s->flip;
    return inputSample;
}

/* ---------- Fracture2 (FOLD): DRIVE, FRACT, THRESH ---------- */
typedef struct { double density, threshold; int stages; } AwFrac;
static void aw_frac_set(AwFrac *s, double A, double B, double C) { s->density = A * 10.0; s->stages = (int)(B * 8.0); s->threshold = C; }
static inline double aw_frac_tick(AwFrac *s, double inputSample) {
    inputSample *= s->density;
    for (int x = 0; x < s->stages; x++) {
        inputSample *= (aw_fabs(inputSample) + 1.0);
        if (inputSample > 1e300) inputSample = 1e300; if (inputSample < -1e300) inputSample = -1e300;   /* the plugin would reach inf */
    }
    if (inputSample > AW_PI_2) inputSample = (aw_sin(inputSample) * s->threshold) + (1.0 * (1.0 - s->threshold));
    else if (inputSample < -AW_PI_2) inputSample = (aw_sin(inputSample) * s->threshold) + (-1.0 * (1.0 - s->threshold));
    else inputSample = aw_sin(inputSample);
    return inputSample;
}

/* ---------- Pressure5 (PRESS): PRESS, SPEED, MEWI; PAWCLAW and OUTPUT at their defaults ---------- */
enum { fix_freq, fix_reso, fix_a0, fix_a1, fix_a2, fix_b1, fix_b2, fix_sL1, fix_sL2, fix_total };
typedef struct {
    double muSpeedA, muSpeedB, muCoefA, muCoefB, muVary, slewMax, last, inter[17]; int flip, wasPos, wasNeg, spacing;
    double fixA[fix_total], fixB[fix_total];
    double threshold, muMakeupGain, release, fastest, mewinessRef, pawsClaws, outputGain;
} AwPress;
static void aw_press_init(AwPress *s) { s->muSpeedA = s->muSpeedB = 10000; s->muCoefA = s->muCoefB = 1; s->muVary = 1; }
static void aw_press_set(AwPress *s, double A, double B, double C, double D, double E, double sr) {
    double overallscale = sr / 44100.0;
    int spacing = (int)aw_floor(overallscale); if (spacing < 1) spacing = 1; if (spacing > 16) spacing = 16; s->spacing = spacing;
    s->threshold = 1.0 - (A * 0.95);
    s->muMakeupGain = 1.0 / s->threshold;
    double release = aw_pow((1.28 - B), 5) * 32768.0, fastest = aw_sqrt(release);
    s->release = release / overallscale; s->fastest = fastest / overallscale;
    s->mewinessRef = C;
    s->pawsClaws = -(D - 0.5) * 1.618033988749894848204586;
    s->outputGain = (E * 2.0) * (E * 2.0);
    s->fixA[fix_freq] = 24000.0 / sr; s->fixA[fix_reso] = 0.7071;
    double K = aw_tan(AW_PI * s->fixA[fix_freq]);
    double norm = 1.0 / (1.0 + K / s->fixA[fix_reso] + K * K);
    s->fixA[fix_a0] = K * K * norm; s->fixA[fix_a1] = 2.0 * s->fixA[fix_a0]; s->fixA[fix_a2] = s->fixA[fix_a0];
    s->fixA[fix_b1] = 2.0 * (K * K - 1.0) * norm; s->fixA[fix_b2] = (1.0 - K / s->fixA[fix_reso] + K * K) * norm;
    for (int x = 0; x < fix_sL1; x++) s->fixB[x] = s->fixA[x];
}
static inline double aw_press_mu(double *spd, double *coef, double sense, double thr, double rel, double fast, double *vary) {
    if (sense > thr) {
        *vary = thr / sense;
        double atk = aw_sqrt(aw_fabs(*spd));
        *coef = *coef * (atk - 1.0);
        *coef = *coef + (*vary < thr ? thr : *vary);
        *coef = *coef / atk;
    } else {
        *coef = *coef * ((*spd * *spd) - 1.0);
        *coef = *coef + 1.0;
        *coef = *coef / (*spd * *spd);
    }
    double ns = *spd * (*spd - 1);
    ns = ns + aw_fabs(sense * rel) + fast;
    *spd = ns / *spd;
    return *coef;
}
static inline double aw_press_tick(AwPress *s, double inputSample) {
    inputSample = inputSample * s->muMakeupGain;
    if (s->fixA[fix_freq] < 0.4999) {
        double temp = (inputSample * s->fixA[fix_a0]) + s->fixA[fix_sL1];
        s->fixA[fix_sL1] = (inputSample * s->fixA[fix_a1]) - (temp * s->fixA[fix_b1]) + s->fixA[fix_sL2];
        s->fixA[fix_sL2] = (inputSample * s->fixA[fix_a2]) - (temp * s->fixA[fix_b2]);
        inputSample = temp;
    }
    double inputSense = aw_fabs(inputSample);
    double mewiness = aw_sin(s->mewinessRef + (s->slewMax * s->pawsClaws));
    int positivemu = 1; if (mewiness < 0) { positivemu = 0; mewiness = -mewiness; }
    double c = s->flip ? aw_press_mu(&s->muSpeedA, &s->muCoefA, inputSense, s->threshold, s->release, s->fastest, &s->muVary)
                       : aw_press_mu(&s->muSpeedB, &s->muCoefB, inputSense, s->threshold, s->release, s->fastest, &s->muVary);
    double coefficient = positivemu ? c * c : aw_sqrt(c);
    coefficient = (coefficient * mewiness) + (c * (1.0 - mewiness));
    inputSample *= coefficient;
    if (s->outputGain != 1.0) inputSample *= s->outputGain;
    s->flip = !s->flip;
    if (s->fixB[fix_freq] < 0.49999) {
        double temp = (inputSample * s->fixB[fix_a0]) + s->fixB[fix_sL1];
        s->fixB[fix_sL1] = (inputSample * s->fixB[fix_a1]) - (temp * s->fixB[fix_b1]) + s->fixB[fix_sL2];
        s->fixB[fix_sL2] = (inputSample * s->fixB[fix_a2]) - (temp * s->fixB[fix_b2]);
        inputSample = temp;
    }
    s->slewMax = aw_fabs(inputSample - s->last);
    if (inputSample > 4.0) inputSample = 4.0; if (inputSample < -4.0) inputSample = -4.0;
    if (s->wasPos) {
        if (inputSample < s->last) s->last = 0.7058208 + (inputSample * 0.2609148);
        else s->last = 0.2491717 + (s->last * 0.7390851);
    } s->wasPos = 0;
    if (inputSample > 0.9549925859) { s->wasPos = 1; inputSample = 0.7058208 + (s->last * 0.2609148); }
    if (s->wasNeg) {
        if (inputSample > s->last) s->last = -0.7058208 + (inputSample * 0.2609148);
        else s->last = -0.2491717 + (s->last * 0.7390851);
    } s->wasNeg = 0;
    if (inputSample < -0.9549925859) { s->wasNeg = 1; inputSample = -0.7058208 + (s->last * 0.2609148); }
    s->inter[s->spacing] = inputSample;
    inputSample = s->last;
    for (int x = s->spacing; x > 0; x--) s->inter[x - 1] = s->inter[x];
    s->last = s->inter[0];
    return inputSample;
}

/* ---------- ToTape8 (TAPE): INPUT, TILT, FLUTTER; SHAPE, FLUT SPEED, BIAS, HEAD BUMP, HEAD FREQ, OUTPUT at their defaults ---------- */
enum { hdb_freq, hdb_reso, hdb_a0, hdb_a1, hdb_a2, hdb_b1, hdb_b2, hdb_sL1, hdb_sL2, hdb_total };
typedef struct {
    double iirEnc, iirDec, compEnc, compDec, avgEnc, avgDec, d[1002], sweep, nextmax, gslew[27], iirMidRoller, iirLowCutoff, headBump;
    double hdbA[hdb_total], hdbB[hdb_total], last, inter[17]; int gcount, wasPos, wasNeg, spacing; uint32_t fpd;
    double inputGain, dublyAmount, outlyAmount, iirEncFreq, iirDecFreq, iirMidFreq, flutDepth, flutFrequency, bias, underBias;
    double headBumpDrive, headBumpMix, iirSubFreq, outputGain, overallscale;
} AwTape;
static void aw_tape_init(AwTape *s, uint32_t seed) { s->compEnc = s->compDec = 1.0; s->sweep = AW_PI; s->nextmax = 0.5; s->fpd = seed | 16386u; }
static void aw_tape_set(AwTape *s, double A, double B, double C, double D, double E, double F, double G, double H, double I, double sr) {
    double overallscale = sr / 44100.0; s->overallscale = overallscale;
    int spacing = (int)aw_floor(overallscale); if (spacing < 1) spacing = 1; if (spacing > 16) spacing = 16; s->spacing = spacing;
    s->inputGain = (A * 2.0) * (A * 2.0);
    s->dublyAmount = B * 2.0;
    s->outlyAmount = (1.0 - B) * -2.0; if (s->outlyAmount < -1.0) s->outlyAmount = -1.0;
    s->iirEncFreq = (1.0 - C) / overallscale; s->iirDecFreq = C / overallscale; s->iirMidFreq = ((C * 0.618) + 0.382) / overallscale;
    s->flutDepth = aw_pow(D, 6) * overallscale * 50; if (s->flutDepth > 498.0) s->flutDepth = 498.0;
    s->flutFrequency = (0.02 * E * E * E) / overallscale;
    double bias = (F * 2.0) - 1.0; s->bias = bias;
    double underBias = (aw_pow(bias, 4) * 0.25) / overallscale, overBias = aw_pow(1.0 - bias, 3) / overallscale;
    if (bias > 0.0) underBias = 0.0;
    if (bias < 0.0) overBias = 1.0 / overallscale;
    s->underBias = underBias;
    for (int k = 8; k >= 0; k--) { s->gslew[k * 3 + 2] = overBias; overBias *= 1.618033988749894848204586; }   /* threshold9 .. threshold1 */
    s->headBumpDrive = (G * 0.1) / overallscale; s->headBumpMix = G * 0.5;
    s->iirSubFreq = (aw_sin(G * AW_PI) * 0.008) / overallscale;
    s->hdbA[hdb_freq] = (((H * H) * 175.0) + 25.0) / sr;
    s->hdbB[hdb_freq] = s->hdbA[hdb_freq] * 0.9375;
    s->hdbB[hdb_reso] = s->hdbA[hdb_reso] = 0.618033988749894848204586;
    s->hdbB[hdb_a1] = s->hdbA[hdb_a1] = 0.0;
    for (int q = 0; q < 2; q++) { double *h = q ? s->hdbB : s->hdbA;
        double K = aw_tan(AW_PI * h[hdb_freq]), norm = 1.0 / (1.0 + K / h[hdb_reso] + K * K);
        h[hdb_a0] = K / h[hdb_reso] * norm; h[hdb_a2] = -h[hdb_a0];
        h[hdb_b1] = 2.0 * (K * K - 1.0) * norm; h[hdb_b2] = (1.0 - K / h[hdb_reso] + K * K) * norm; }
    s->outputGain = I * 2.0;
}
static inline double aw_tape_tick(AwTape *s, double inputSample) {
    if (s->inputGain != 1.0) inputSample *= s->inputGain;
    s->iirEnc = (s->iirEnc * (1.0 - s->iirEncFreq)) + (inputSample * s->iirEncFreq);
    double highPart = ((inputSample - s->iirEnc) * 2.848);
    highPart += s->avgEnc; s->avgEnc = (inputSample - s->iirEnc) * 1.152;
    if (highPart > 1.0) highPart = 1.0; if (highPart < -1.0) highPart = -1.0;
    double dubly = aw_fabs(highPart);
    if (dubly > 0.0) {
        double adjust = aw_log(1.0 + (255.0 * dubly)) / 2.40823996531;
        if (adjust > 0.0) dubly /= adjust;
        s->compEnc = (s->compEnc * (1.0 - s->iirEncFreq)) + (dubly * s->iirEncFreq);
        inputSample += ((highPart * s->compEnc) * s->dublyAmount);
    }
    if (s->flutDepth > 0.0) {
        if (s->gcount < 0 || s->gcount > 999) s->gcount = 999;
        s->d[s->gcount] = inputSample;
        int count = s->gcount;
        double offset = s->flutDepth + (s->flutDepth * aw_sin(s->sweep));
        s->sweep += s->nextmax * s->flutFrequency;
        if (s->sweep > (AW_PI * 2.0)) {
            s->sweep -= AW_PI * 2.0;
            double flutA = 0.24 + (s->fpd / (double)4294967295u * 0.74);
            s->fpd ^= s->fpd << 13; s->fpd ^= s->fpd >> 17; s->fpd ^= s->fpd << 5;
            double flutB = 0.24 + (s->fpd / (double)4294967295u * 0.74);
            if (aw_fabs(flutA - aw_sin(s->sweep + s->nextmax)) < aw_fabs(flutB - aw_sin(s->sweep + s->nextmax))) s->nextmax = flutA; else s->nextmax = flutB;
        }
        count += (int)aw_floor(offset);
        double fr = offset - aw_floor(offset);
        inputSample = (s->d[count - ((count > 999) ? 1000 : 0)] * (1 - fr));
        inputSample += (s->d[count + 1 - ((count + 1 > 999) ? 1000 : 0)] * fr);
        s->gcount--;
    }
    if (aw_fabs(s->bias) > 0.001) {
        for (int x = 0; x < 27; x += 3) {
            if (s->underBias > 0.0) {
                double stuck = aw_fabs(inputSample - (s->gslew[x] / 0.975)) / s->underBias;
                if (stuck < 1.0) inputSample = (inputSample * stuck) + ((s->gslew[x] / 0.975) * (1.0 - stuck));
            }
            if ((inputSample - s->gslew[x]) > s->gslew[x + 2]) inputSample = s->gslew[x] + s->gslew[x + 2];
            if (-(inputSample - s->gslew[x]) > s->gslew[x + 2]) inputSample = s->gslew[x] - s->gslew[x + 2];
            s->gslew[x] = inputSample * 0.975;
        }
    }
    s->iirMidRoller = (s->iirMidRoller * (1.0 - s->iirMidFreq)) + (inputSample * s->iirMidFreq);
    double Highs = inputSample - s->iirMidRoller, Lows = s->iirMidRoller;
    if (s->iirSubFreq > 0.0) { s->iirLowCutoff = (s->iirLowCutoff * (1.0 - s->iirSubFreq)) + (Lows * s->iirSubFreq); Lows -= s->iirLowCutoff; }
    if (Lows > 1.57079633) Lows = 1.57079633; if (Lows < -1.57079633) Lows = -1.57079633;
    Lows = aw_sin(Lows);
    double thinned = aw_fabs(Highs) * 1.57079633;
    if (thinned > 1.57079633) thinned = 1.57079633;
    thinned = 1.0 - aw_cos(thinned);
    if (Highs < 0) thinned = -thinned;
    Highs -= thinned;
    double headBumpSample = 0.0;
    if (s->headBumpMix > 0.0) {
        s->headBump += (Lows * s->headBumpDrive);
        s->headBump -= (s->headBump * s->headBump * s->headBump * (0.0618 / aw_sqrt(s->overallscale)));
        double *a = s->hdbA, *b = s->hdbB;
        double biq = (s->headBump * a[hdb_a0]) + a[hdb_sL1];
        a[hdb_sL1] = (s->headBump * a[hdb_a1]) - (biq * a[hdb_b1]) + a[hdb_sL2];
        a[hdb_sL2] = (s->headBump * a[hdb_a2]) - (biq * a[hdb_b2]);
        headBumpSample = (biq * b[hdb_a0]) + b[hdb_sL1];
        b[hdb_sL1] = (biq * b[hdb_a1]) - (headBumpSample * b[hdb_b1]) + b[hdb_sL2];
        b[hdb_sL2] = (biq * b[hdb_a2]) - (headBumpSample * b[hdb_b2]);
    }
    inputSample = Lows + Highs + (headBumpSample * s->headBumpMix);
    s->iirDec = (s->iirDec * (1.0 - s->iirDecFreq)) + (inputSample * s->iirDecFreq);
    highPart = ((inputSample - s->iirDec) * 2.628);
    highPart += s->avgDec; s->avgDec = (inputSample - s->iirDec) * 1.372;
    if (highPart > 1.0) highPart = 1.0; if (highPart < -1.0) highPart = -1.0;
    dubly = aw_fabs(highPart);
    if (dubly > 0.0) {
        double adjust = aw_log(1.0 + (255.0 * dubly)) / 2.40823996531;
        if (adjust > 0.0) dubly /= adjust;
        s->compDec = (s->compDec * (1.0 - s->iirDecFreq)) + (dubly * s->iirDecFreq);
        inputSample += ((highPart * s->compDec) * s->outlyAmount);
    }
    if (s->outputGain != 1.0) inputSample *= s->outputGain;
    if (inputSample > 4.0) inputSample = 4.0; if (inputSample < -4.0) inputSample = -4.0;
    if (s->wasPos) {
        if (inputSample < s->last) s->last = 0.7058208 + (inputSample * 0.2609148);
        else s->last = 0.2491717 + (s->last * 0.7390851);
    } s->wasPos = 0;
    if (inputSample > 0.9549925859) { s->wasPos = 1; inputSample = 0.7058208 + (s->last * 0.2609148); }
    if (s->wasNeg) {
        if (inputSample > s->last) s->last = -0.7058208 + (inputSample * 0.2609148);
        else s->last = -0.2491717 + (s->last * 0.7390851);
    } s->wasNeg = 0;
    if (inputSample < -0.9549925859) { s->wasNeg = 1; inputSample = -0.7058208 + (s->last * 0.2609148); }
    s->inter[s->spacing] = inputSample;
    inputSample = s->last;
    for (int x = s->spacing; x > 0; x--) s->inter[x - 1] = s->inter[x];
    s->last = s->inter[0];
    return inputSample;
}

/* ---------- Huge (HUGE): HUGE, NASTY ---------- */
typedef struct { double p3, p5, p7, p9, p11, p13, prevOut, l3, l5, l7, l9, l11, l13; double huge, threshold, attack, release; } AwHuge;
static void aw_huge_init(AwHuge *s) { s->l3 = s->l5 = s->l7 = s->l9 = s->l11 = s->l13 = 1.0; }
static void aw_huge_set(AwHuge *s, double A, double B, double sr) {
    double overallscale = sr / 44100.0;
    s->huge = A; s->threshold = (B * 0.05) + 0.05;
    s->attack = (s->threshold * 8.0) / overallscale; s->release = (s->threshold * 8.0) / overallscale;
}
static inline double aw_huge_tick(AwHuge *s, double x) {
    x *= s->huge;
    double i3 = x * x * x, o3 = ((4.0 * i3) - (3.0 * x)) * -0.36;
    double i5 = i3 * x * x, o5 = ((16.0 * i5) - (20.0 * i3) + (5.0 * x)) * 0.2025;
    double i7 = i5 * x * x, o7 = ((64.0 * i7) - (112.0 * i5) + (56.0 * i3) - (7.0 * x)) * -0.1444;
    double i9 = i7 * x * x, o9 = ((256.0 * i9) - (576.0 * i7) + (432.0 * i5) - (120.0 * i3) + (9.0 * x)) * 0.1225;
    double i11 = i9 * x * x, o11 = ((1024.0 * i11) - (2816.0 * i9) + (2816.0 * i7) - (1232.0 * i5) + (220.0 * i3) - (11.0 * x)) * -0.1024;
    double i13 = i11 * x * x, o13 = ((4096.0 * i13) - (13312.0 * i11) + (16640.0 * i9) - (9984.0 * i7) + (2912.0 * i5) - (364.0 * i3) + (13.0 * x)) * 0.09;
    double th = s->threshold, at = s->attack, re = s->release;
    if (aw_fabs(o3 - s->p3) < th) s->l3 += re; else s->l3 -= at; s->p3 = o3;
    if (aw_fabs(o5 - s->p5) < th) s->l5 += re; else s->l5 -= at; s->p5 = o5;
    if (aw_fabs(o7 - s->p7) < th) s->l7 += re; else s->l7 -= at; s->p7 = o7;
    if (aw_fabs(o9 - s->p9) < th) s->l9 += re; else s->l9 -= at; s->p9 = o9;
    if (aw_fabs(o11 - s->p11) < th) s->l11 += re; else s->l11 -= at; s->p11 = o11;
    if (aw_fabs(o13 - s->p13) < th) s->l13 += re; else s->l13 -= at; s->p13 = o13;
    if (s->l3 > 1.0)  { s->l3 = 1.0; }
    if (s->l5 > 1.0)  { s->l3 = 1.0; s->l5 = 1.0; }
    if (s->l7 > 1.0)  { s->l3 = 1.0; s->l5 = 1.0; s->l7 = 1.0; }
    if (s->l9 > 1.0)  { s->l3 = 1.0; s->l5 = 1.0; s->l7 = 1.0; s->l9 = 1.0; }
    if (s->l11 > 1.0) { s->l3 = 1.0; s->l5 = 1.0; s->l7 = 1.0; s->l9 = 1.0; s->l11 = 1.0; }
    if (s->l13 > 1.0) { s->l3 = 1.0; s->l5 = 1.0; s->l7 = 1.0; s->l9 = 1.0; s->l11 = 1.0; s->l13 = 1.0; }
    if (s->l3 < 0.0)  { s->l3 = 0.0; s->l5 = 0.0; s->l7 = 0.0; s->l9 = 0.0; s->l11 = 0.0; s->l13 = 0.0; }
    if (s->l5 < 0.0)  { s->l5 = 0.0; s->l7 = 0.0; s->l9 = 0.0; s->l11 = 0.0; s->l13 = 0.0; }
    if (s->l7 < 0.0)  { s->l7 = 0.0; s->l9 = 0.0; s->l11 = 0.0; s->l13 = 0.0; }
    if (s->l9 < 0.0)  { s->l9 = 0.0; s->l11 = 0.0; s->l13 = 0.0; }
    if (s->l11 < 0.0) { s->l11 = 0.0; s->l13 = 0.0; }
    if (s->l13 < 0.0) { s->l13 = 0.0; }
    double ch = (o3 * s->l3) + (o5 * s->l5) + (o7 * s->l7) + (o9 * s->l9) + (o11 * s->l11) + (o13 * s->l13);
    x += ((ch + s->prevOut) * 0.5);
    s->prevOut = ch;
    return x;
}

/* one slot's Airwindows state: only the effect that sits in the slot is used */
typedef union { AwClip clip; AwDens dens; AwTube tube; AwSpiral spiral; AwFrac frac; AwPress press; AwTape tape; AwHuge huge; TankCore tank; } AwState;
#endif
