/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * ILCE-7RM2 synthetic still development. Adapted from the CamCore curve
 * and colour model in Oein/a5000-emulator 05742f1 (cxd90014_aif.c).
 * Our input is an sRGB fixture, so undo its transfer function first.
 * Keep the original samples separate for the RGGB and metering paths.
 */
typedef struct DevelopRegisters {
    uint32_t wb[3], mx[9], tc[96];
    uint32_t exposure;
} DevelopRegisters;

typedef struct A7r2Develop {
    DevelopRegisters regs;
    uint32_t pending_exposure;
    uint32_t version;
    uint16_t linear[256];
    uint8_t curve[4097];
    int32_t matrix[3][3];
} A7r2Develop;

static uint32_t develop_read(hwaddr addr)
{
    return address_space_ldl_le(&address_space_memory, addr,
                                MEMTXATTRS_UNSPECIFIED, NULL);
}

static bool develop_curve(A7r2Develop *d)
{
    unsigned x = 0, y = 0;
    const uint32_t *tc = d->regs.tc;

    if (tc[95] < 512) {
        return false;
    }
    d->curve[0] = 0;
    for (unsigned k = 0; k < 96; k++) {
        unsigned step = k < 32 ? 8 : 16u << (k / 16 - 2);
        if (tc[k] < y || tc[k] > 1023) {
            return false;
        }
        for (unsigned i = 1; i <= step; i++) {
            unsigned v = y * (step - i) + tc[k] * i;
            d->curve[++x] = (v * 255 + 511 * step) / (1023 * step);
        }
        y = tc[k];
    }
    return true;
}

static void develop_matrix(A7r2Develop *d)
{
    /* Fixture neutral, not a measured sensor calibration. */
    static const unsigned white[3] = { 561, 256, 679 };
    double gain[3] = { 1, 1, 1 };
    bool valid = true, wb = true;
    const uint32_t *w = d->regs.wb;

    for (int r = 0; r < 3; r++) {
        int64_t sum = 0;
        wb &= w[r] > 0 && w[r] < 8192;
        for (int c = 0; c < 3; c++) {
            int32_t m = d->regs.mx[3 * r + c];
            valid &= m >= -4096 && m <= 4096;
            sum += m;
        }
        valid &= sum > 512 && sum < 2048;
    }
    for (int c = 0; c < 3; c++) {
        if (wb) {
            gain[c] = CLAMP((double)w[c] * white[1] / (w[1] * white[c]),
                            0.125, 8.0);
        }
        for (int r = 0; r < 3; r++) {
            int32_t m = valid ? (int32_t)d->regs.mx[3 * r + c] : 1024 * (r == c);
            d->matrix[r][c] = lrint(m * gain[c]);
        }
    }
}

static void develop_rgb(const A7r2Develop *d, uint8_t rgb[3])
{
    int a = d->linear[rgb[0]], b = d->linear[rgb[1]], c = d->linear[rgb[2]];

    for (int k = 0; k < 3; k++) {
        const int32_t *m = d->matrix[k];
        int64_t mixed = a * m[0] + b * m[1] + c * m[2];
        int v = (mixed * d->regs.exposure + (1 << 19)) >> 20;
        rgb[k] = d->curve[CLAMP(v, 0, 4096)];
    }
}

/* Sample once per output frame, never per pixel. Do not combine a live
 * matrix and a stale tone curve from the idle F321 bank. */
static uint32_t develop_update(A7r2Develop *d)
{
    DevelopRegisters regs;

    regs.exposure = d->pending_exposure;
    for (unsigned i = 0; i < 3; i++) {
        regs.wb[i] = develop_read(0xf3011900 + 4 * i);
    }
    for (unsigned i = 0; i < 9; i++) {
        regs.mx[i] = develop_read(0xf301550c + 4 * i);
    }
    for (unsigned i = 0; i < 96; i++) {
        regs.tc[i] = develop_read(0xf3015300 + 4 * i);
    }
    if (d->version && !memcmp(&d->regs, &regs, sizeof(regs))) {
        return d->version;
    }
    d->regs = regs;
    if (!d->version) {
        for (int i = 0; i < 256; i++) {
            double c = i / 255.0;
            double l = c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
            d->linear[i] = lrint(l * 4096);
        }
    }
    develop_matrix(d);
    if (!develop_curve(d)) {
        /* Boot, reset or a partially programmed curve. */
        for (int i = 0; i <= 4096; i++) {
            double l = i / 4096.0;
            double c = l <= 0.0031308 ? 12.92 * l : 1.055 * pow(l, 1 / 2.4) - 0.055;
            d->curve[i] = lrint(c * 255);
        }
    }
    return ++d->version;
}
