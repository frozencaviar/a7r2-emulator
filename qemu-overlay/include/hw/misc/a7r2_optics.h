/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef HW_MISC_A7R2_OPTICS_H
#define HW_MISC_A7R2_OPTICS_H

#include "hw/qdev-core.h"
#include "hw/misc/cxd90014_zima.h"

typedef struct A7r2Preview {
    uint32_t base, width, height, pitch;
    uint32_t *rgb;
} A7r2Preview;

/* Board-owned references. The sensor sees the scene before the display LUT. */
typedef struct A7r2Optics {
    DeviceState *sensor, *lens, *source;
    CxdStill *still;
    A7r2Preview frames[4];
    unsigned next;
    bool develop;
} A7r2Optics;

void a7r2_opd_set_optics(DeviceState *dev, A7r2Optics *optics);
void a7r2_aif_set_optics(DeviceState *dev, A7r2Optics *optics);
unsigned a7r2_preview_zoom10(DeviceState *dev);
void a7r2_vph_set_optics(DeviceState *dev, A7r2Optics *optics);
void a7r2_develop_enable(CxdStill *still);
void a7r2_develop_exposure(CxdStill *still, double scale);
void a7r2_develop_prepare(CxdStill *still);
uint32_t a7r2_still_sample(CxdStill *still, unsigned x, unsigned y,
                           unsigned w, unsigned h, bool develop);
double a7r2_sensor_exposure(DeviceState *dev);
uint8_t a7r2_scene_luma(DeviceState *dev, unsigned x, unsigned y,
                        unsigned w, unsigned h);

static inline uint8_t a7r2_luma(uint32_t rgb)
{
    return (77 * ((rgb >> 16) & 255) + 150 * ((rgb >> 8) & 255) +
            29 * (rgb & 255) + 128) >> 8;
}
#endif
