/* SPDX-License-Identifier: GPL-2.0-only */
/* E-mount model interface from Oein/a5000-emulator 05742f1. */
#ifndef HW_MISC_CXD90014_LENS_H
#define HW_MISC_CXD90014_LENS_H

#include "hw/qdev-core.h"

/* Light through the iris relative to the wide-open stop; 1.0 without iris data. */
double a5k_lens_transmission(DeviceState *dev);
/* Contrast 0..1 of a subject whose sharp focus position is @subject. */
double a5k_lens_contrast(DeviceState *dev, uint16_t subject);
/* The aperture the lens reports now, Av code (Av + 16) x 256; 0 = none. */
uint16_t a5k_lens_av(DeviceState *dev);

#endif
