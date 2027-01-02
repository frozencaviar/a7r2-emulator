/*
 * CXD90014 P2S ("parallel-to-serial") sensor register writer, unit 0 (a5000).
 *
 * PA 0xF3C00300..0xF3C009FF (the driver's unit table av-cam dword_43B1DC5C
 * = {0xF3C00300, 0xF3C00800, 0xF3C00900}), GIC IRQ 38.  The device covers
 * the whole page 0xF3C00000..0xF3C00FFF: QEMU's TLB cannot map an MMIO
 * region whose start is not page aligned across a page (the in-page offset
 * collides with the section index), and the guest page size is 1 KiB here.
 * 0xF3C00000..0x2FF and 0xA00..0xFFF read back as written (-d unimp).
 * The IMX156 imager is configured only through this write-only serialiser
 * (docs/RE_SENSOR_ISP.md §1.3).  Register use by av-cam.bin 1.10:
 *
 *   0x300 bit0 set at config; 0x304 bit0, 0x308 bits0-2 = sync config;
 *         0x30C low byte = byte count/flags               (436AE62C/436AE684)
 *   0x340 + 4*i  payload, one byte per word               (436AE6A4)
 *   0x800 mode bits0-1, 0x808 kick toggle 1,0,1            (436AE62C/436AE734)
 *   0x904 bit0  transfer-done status; written |=1 before every start and by
 *               the IRQ 38 handler as ack -> write-1-to-clear (436AE758,
 *               436AE784 via ISR 436AE3EC)
 *   0x908 bit0  start / busy: the driver sets it to start a transfer and
 *               refuses a new one while it reads 1 (43A49854, 436AE7A8)
 *
 * Model: a start (0x908 bit0 written 1) completes after a short serial
 * transfer time; then 0x908 bit0 clears, 0x904 bit0 sets and IRQ 38 is
 * raised until 0x904 bit0 is written 1.  The transfer time is a
 * hypothesis: the driver waits at most 1-2 ms (436AE4EC / 436AE458).
 * Everything else reads back as written; accesses outside the registers
 * named above are logged under -d unimp.
 */

#include "qemu/osdep.h"
#include "hw/misc/a7r2_optics.h"
#include "hw/sysbus.h"
#include "hw/irq.h"
#include "hw/qdev-properties.h"
#include "qemu/timer.h"
#include "qemu/log.h"
#include "qemu/module.h"
#include "qom/object.h"
#include "trace.h"

#define TYPE_CXD_P2S "cxd90014-p2s"
OBJECT_DECLARE_SIMPLE_TYPE(P2SState, CXD_P2S)

#define P2S_BASE   0xF3C00000
#define P2S_SIZE   0x1000
#define O(pa)      ((pa) - P2S_BASE)
#define XFER_US    50               /* hypothesis: < the 1 ms driver wait */

struct P2SState {
    SysBusDevice parent_obj;
    MemoryRegion mr;
    uint32_t r[P2S_SIZE / 4];
    uint32_t status;                /* 0x904 */
    bool busy;                      /* 0x908 bit0 */
    bool dfe;
    uint32_t exposure[3]; /* per mille relative to the live reference */
    unsigned kick_step;
    QEMUTimer *done;
    qemu_irq irq;
};

#define R(o) (s->r[(o) / 4])

static bool p2s_known(hwaddr off)
{
    hwaddr pa = off + P2S_BASE;
    return (pa >= 0xF3C00300 && pa <= 0xF3C0030C) || (pa >= 0xF3C00340 && pa < 0xF3C00500) ||
           pa == 0xF3C00800 || pa == 0xF3C00808 ||
           pa == 0xF3C00904 || pa == 0xF3C00908;
}

static void p2s_update(P2SState *s)
{
    qemu_set_irq(s->irq, s->status & 1);
}

static void p2s_done(void *opaque)
{
    P2SState *s = opaque;
    s->busy = false;
    s->status |= 1;
    trace_cxd_p2s_done();
    p2s_update(s);
}

/* 4.01 DFE0 writes 81 70 81 00 00, then a contiguous IMX251 bank.
 * The observed 1/60 plateau is SHR=751 in the 1500-line mode.
 * The crop mode, gain law and readout delay are model approximations.
 * Ignore short config transfers and the other two packets in the pass. */
static void p2s_exposure_packet(P2SState *s)
{
    uint8_t b[38];
    unsigned frame, shutter, gain;

    for (unsigned i = 0; i < sizeof(b); i++) {
        b[i] = R(0x340 + 4 * i);
    }
    if (memcmp(b, "\x81\x70\x81\x00\x00", 5) ||
        (b[5] != 0x6c && b[5] != 0x8c) || b[6] > 1 || b[7] != 0x10) {
        return;
    }
    frame = b[6] ? 1300 : 1500;
    shutter = lduw_le_p(b + 12);
    gain = lduw_le_p(b + 36) & 0xfff;
    if (shutter >= frame || gain > 0xfc0 || b[8] > 15) {
        return;
    }
    /* Normalize the observed minimum steady live gain (about 0x916).
     * This is relative light for metering, not a calibrated ISO. */
    s->exposure[2] = s->exposure[1];
    s->exposure[1] = s->exposure[0];
    s->exposure[0] = (uint64_t)(frame * (1 + b[8]) - shutter) * 1000 *
                     (4096 - 0x916) / (frame * (4096 - gain));
}

double a7r2_sensor_exposure(DeviceState *dev)
{
    return dev ? CXD_P2S(dev)->exposure[2] / 1000.0 : 1.0;
}

static void p2s_start(P2SState *s)
{
    if (s->dfe) {
        p2s_exposure_packet(s);
    }
    /* payload words 0x340.. hold one byte each; log the first 16 */
    uint32_t b[16];
    for (int i = 0; i < 16; i++) {
        b[i] = R(O(0xF3C00340) + 4 * i) & 0xff;
    }
    trace_cxd_p2s_start(R(O(0xF3C0030C)) & 0xff,
                        b[0] << 24 | b[1] << 16 | b[2] << 8 | b[3],
                        b[4] << 24 | b[5] << 16 | b[6] << 8 | b[7],
                        b[8] << 24 | b[9] << 16 | b[10] << 8 | b[11],
                        b[12] << 24 | b[13] << 16 | b[14] << 8 | b[15]);
    s->busy = true;
    timer_mod(s->done, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) +
              XFER_US * SCALE_US);
}

static uint64_t p2s_read(void *opaque, hwaddr off, unsigned size)
{
    P2SState *s = opaque;
    uint32_t v;

    switch (off + P2S_BASE) {
    case 0xF3C00904:
        v = s->status;
        break;
    case 0xF3C00908:
        v = (R(off) & ~1u) | s->busy;
        break;
    default:
        v = R(off);
        break;
    }
    if (!p2s_known(off)) {
        qemu_log_mask(LOG_UNIMP, "cxd90014-p2s: rd 0x%08" HWADDR_PRIx
                      " -> 0x%x\n", off + P2S_BASE, v);
    }
    return v;
}

static void p2s_write(void *opaque, hwaddr off, uint64_t v, unsigned size)
{
    P2SState *s = opaque;

    switch (off + P2S_BASE) {
    case 0xF3C00800:
        s->kick_step = 0;
        R(off) = v;
        return;
    case 0xF3C00808:
        /* ILCE-7RM2 4.01, 437144f0: after the staging interrupt
         * the DFE driver writes mode 2 and strobes 1,0,1 here.
         * The second wait (43714338) needs its own completion. */
        if (s->dfe && R(0x800) == 2) {
            /* Only the final 1 starts the transfer, even if the vCPU
             * was descheduled for more than XFER_US between writes. */
            if (v & 1) {
                if (s->kick_step == 2) {
                    s->kick_step = 0;
                    if (!s->busy) {
                        p2s_start(s);
                    }
                } else {
                    s->kick_step = 1;
                }
            } else {
                s->kick_step = s->kick_step == 1 ? 2 : 0;
            }
        }
        R(off) = v;
        return;
    case 0xF3C00904:
        s->status &= ~v;
        p2s_update(s);
        return;
    case 0xF3C00908:
        R(off) = v & ~1u;
        if ((v & 1) && !s->busy) {
            p2s_start(s);
        }
        return;
    }
    if (!p2s_known(off)) {
        qemu_log_mask(LOG_UNIMP, "cxd90014-p2s: wr 0x%08" HWADDR_PRIx
                      " = 0x%" PRIx64 "\n", off + P2S_BASE, v);
    }
    R(off) = v;
}

static const MemoryRegionOps p2s_ops = {
    .read = p2s_read, .write = p2s_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = { .min_access_size = 4, .max_access_size = 4 },
};

static void p2s_reset(DeviceState *dev)
{
    P2SState *s = CXD_P2S(dev);
    memset(s->r, 0, sizeof(s->r));
    s->status = 0;
    for (unsigned i = 0; i < ARRAY_SIZE(s->exposure); i++) {
        s->exposure[i] = 1000;
    }
    s->kick_step = 0;
    s->busy = false;
    timer_del(s->done);
    p2s_update(s);
}

static void p2s_init(Object *obj)
{
    P2SState *s = CXD_P2S(obj);
    memory_region_init_io(&s->mr, obj, &p2s_ops, s, "p2s", P2S_SIZE);
    sysbus_init_mmio(SYS_BUS_DEVICE(obj), &s->mr);
    sysbus_init_irq(SYS_BUS_DEVICE(obj), &s->irq);
    s->done = timer_new_ns(QEMU_CLOCK_VIRTUAL, p2s_done, s);
    object_property_add_uint32_ptr(obj, "x-exposure-permille", &s->exposure[2],
                                   OBJ_PROP_FLAG_READ);
}

static const Property p2s_props[] = {
    DEFINE_PROP_BOOL("dfe", P2SState, dfe, false),
};

static void p2s_class_init(ObjectClass *klass, const void *data)
{
    device_class_set_props(DEVICE_CLASS(klass), p2s_props);
    device_class_set_legacy_reset(DEVICE_CLASS(klass), p2s_reset);
}

static const TypeInfo p2s_info = {
    .name = TYPE_CXD_P2S,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(P2SState),
    .instance_init = p2s_init,
    .class_init = p2s_class_init,
};

static void p2s_register(void)
{
    type_register_static(&p2s_info);
}
type_init(p2s_register)
