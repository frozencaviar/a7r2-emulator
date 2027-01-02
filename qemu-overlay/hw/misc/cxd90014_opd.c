/*
 * CXD90014 OPD block (a5000, fw 1.10).
 *
 * Spec: docs/RE_RAW_DEVELOP.md §4 and §7.3.  Addresses below are av-cam.bin
 * VAs (load address 0x43541000, Thumb).
 *
 * PA 0xF3030000..0xF3031FFF.  Four interrupt units share one layout:
 *   unit 0  +0x100  IRQ 67  ISR 436AC9B4  handler 43ADF086 set_flg(29, st)
 *   unit 1  +0x140  IRQ 68  ISR 436AC9D0  handler 439836D4
 *   unit 2  +0x200  IRQ 69  ISR 436AC9EC  handler 43983750 (IDT sync pass)
 *   unit 3  +0x300  IRQ 70  ISR 436ACA08  handler 43983710
 * (av-cam IRQ records at 0x43E9510C; handlers installed by 43983668 after
 * IDT init 4397BB1C succeeds.)
 *   unit +0x04  status byte, write-1-to-clear (the ISRs write back what they
 *               read; 43A49198 writes 0xFF to all four at init)
 *   unit +0x08  source enable byte (0xFF armed, 0 idle; 43A49190)
 *   IRQ_k level = (status_k & enable_k) != 0.
 *   +0x00C      control.  A write with bit 1 going 0 -> 1 (436ADA9C, the
 *               "start" of the synchronous IDT pass 43973F50) completes
 *               after start-us by setting status bit 0 in every unit whose
 *               enable is non-zero, and clearing bit 1 again.
 *               hypothesis: which unit belongs to which job (only unit 2 /
 *               IRQ 69 is proven, for 43973F50), which status bit the
 *               hardware sets (the handlers do not test it), the self-clear
 *               of bit 1 and the delay.
 *   +0x000..+0x008, unit +0x00/+0x0C, 0xF3031000..0xF30317FF (OPD tables;
 *               436ADB7A clears 512 words at 0xF3031000) and +0x17C0..
 *               +0x17FC (FOPD output address 0x9EC00000 at +0x17C0,
 *               439739F0): read back as written.
 * With still-grid enabled, a still pass also writes synthetic statistics.
 * live-grid separately enables synthetic 99-zone live metering on A7R II.
 */

#include "qemu/osdep.h"
#include "system/address-spaces.h"
#include "hw/sysbus.h"
#include "hw/misc/cxd90014_lens.h"
#include "hw/misc/a7r2_optics.h"
#include "hw/irq.h"
#include "hw/qdev-properties.h"
#include "qemu/timer.h"
#include "qemu/log.h"
#include "qemu/module.h"
#include "qom/object.h"
#include "trace.h"

#define TYPE_CXD_OPD "cxd90014-opd"
OBJECT_DECLARE_SIMPLE_TYPE(CxdOpdState, CXD_OPD)

#define OPD_SIZE    0x2000
#define OPD_CTRL    0x00C
#define OPD_START   0x2u
#define OPD_NUNIT   4
#define OPD_MODE    0x1084
#define OPD_LAYOUT  0x1098
#define OPD_RESULT  0x109c
#define OPD_KIND    0xf48
#define OPD_COLS    11
#define OPD_ROWS    9

static const hwaddr opd_unit[OPD_NUNIT] = { 0x100, 0x140, 0x200, 0x300 };

struct CxdOpdState {
    SysBusDevice parent_obj;
    MemoryRegion mr;
    uint32_t r[OPD_SIZE / 4];
    uint64_t base;
    uint32_t start_us;
    bool still_grid;
    bool live_grid;
    A7r2Optics *optics;
    uint32_t live_metering;
    uint32_t live_windows;
    double scale;
    uint32_t live_layout;
    uint32_t live_result;
    QEMUTimer *done;
    qemu_irq irq[OPD_NUNIT];
};

#define R(o) (s->r[(o) / 4])

static void opd_update(CxdOpdState *s)
{
    for (int k = 0; k < OPD_NUNIT; k++) {
        qemu_set_irq(s->irq[k], (R(opd_unit[k] + 4) &
                                 R(opd_unit[k] + 8) & 0xFF) != 0);
    }
}

/*
 * Compare AlphaPrism's A6000 OPD model. The 4.01 loop at 439031bc
 * reads 11 cells per row at +0x1ec. 43902f78 divides the sum by the
 * 16-bit sample count. Approximate a uniform mid-grey input, with
 * identical sums for both accumulators. Only target the A7R2 DDR.
 */
static void opd_grid(CxdOpdState *s)
{
    uint32_t base = R(0x17d4);
    uint8_t cells[9 * 11 * 12] = { 0 };

    if (base < 0x80000000u || base > 0xc0000000u - 0x1ec - sizeof(cells)) {
        return;
    }
    for (unsigned i = 0; i < sizeof(cells); i += 12) {
        stw_le_p(cells + i, 1024);
        stl_le_p(cells + i + 4, 1024 * 512);
        stl_le_p(cells + i + 8, 1024 * 512);
    }
    address_space_write(&address_space_memory, base + 0x1ec,
                        MEMTXATTRS_UNSPECIFIED, cells, sizeof(cells));
}

/* Adapted from Oein 05742f1, imaging/0015. Window 1 is the full frame.
 * All pointers are offsets in the 7RM2's 1 GiB DDR, including the second
 * pointer inside the window descriptor. Do not wrap them into MMIO. */
static double opd_level(CxdOpdState *s, unsigned x0, unsigned x1,
                        unsigned y0, unsigned y1, unsigned w, unsigned h)
{
    unsigned sum = 0;

    if (!s->live_metering || !s->optics) {
        return 19;
    }
    for (unsigned y = 0; y < 8; y++) {
        for (unsigned x = 0; x < 8; x++) {
            sum += a7r2_scene_luma(s->optics->source, x0 * 16 + (x1 - x0) * (2*x + 1),
                                   y0 * 16 + (y1 - y0) * (2*y + 1), w * 16, h * 16);
        }
    }
    return MIN(sum * s->scale / (64 * 118), 16383.0);
}

static uint32_t opd_level_b(double level)
{
    return MIN(level * 853, 0x1ffff);
}

static void opd_windows(CxdOpdState *s)
{
    uint8_t d[0x16c], sums[32] = { 0 };
    const uint8_t *full = d + 0x92;
    unsigned fx, fy, right, bottom;
    uint32_t desc = s->live_windows, out;

    if (!s->live_metering || !desc || desc > 0x40000000u - sizeof(d) ||
        address_space_read(&address_space_memory, 0x80000000u + desc,
                           MEMTXATTRS_UNSPECIFIED, d, sizeof(d)) != MEMTX_OK) {
        return;
    }
    out = ldl_le_p(d + 0x160);
    fx = lduw_le_p(full);
    fy = lduw_le_p(full + 2);
    right = lduw_le_p(full + 4) + 1;
    bottom = lduw_le_p(full + 6) + 1;
    if (!out || out > 0x40000000u - 0x10 - sizeof(sums) ||
        right <= fx || bottom <= fy) {
        return;
    }
    for (unsigned i = 0; i < 8; i++) {
        const uint8_t *p = d + 0x8a + 8 * i;
        unsigned x0 = lduw_le_p(p), y0 = lduw_le_p(p + 2);
        unsigned x1 = lduw_le_p(p + 4) + 1, y1 = lduw_le_p(p + 6) + 1;

        if (x1 > x0 && y1 > y0 && x0 >= fx && y0 >= fy &&
            x1 <= right && y1 <= bottom) {
            double level = opd_level(s, x0 - fx, x1 - fx, y0 - fy, y1 - fy,
                                     right - fx, bottom - fy);
            uint64_t n = (uint64_t)(x1 - x0) * (y1 - y0) / 4;
            /* 113 is the A5000 calibration assumption. */
            stl_le_p(sums + 4 * i, MIN(opd_level_b(level) * n / 113, UINT32_MAX));
        }
    }
    address_space_write(&address_space_memory, 0x80000010u + out,
                        MEMTXATTRS_UNSPECIFIED, sums, sizeof(sums));
}

/*
 * Live metering uses a different destination from the still record.
 * Compare Oein/a5000-emulator 05742f1, cxd90014_opd.c. On ILCE-7RM2
 * 4.01 the reader at 43ac0668 selects the pass and 43ac04ec consumes
 * the 0x4a4-byte grid. Both bus addresses are offsets into 1 GiB DDR.
 */
static void opd_live_grid(CxdOpdState *s)
{
    uint32_t layout = s->live_layout, result = s->live_result;
    uint8_t edges[OPD_COLS + OPD_ROWS + 2];
    const uint8_t *rows = edges + OPD_COLS + 1;
    uint8_t data[OPD_KIND + 2] = { 0 };

    if (!layout || layout > 0x40000000u - 0x10 - sizeof(edges) ||
        !result || result > 0x40000000u - sizeof(data)) {
        return;
    }
    if (address_space_read(&address_space_memory, 0x80000000u + layout + 0x10,
                           MEMTXATTRS_UNSPECIFIED, edges,
                           sizeof(edges)) != MEMTX_OK) {
        return;
    }
    for (unsigned y = 0; y < OPD_ROWS; y++) {
        for (unsigned x = 0; x < OPD_COLS; x++) {
            int w = edges[x + 1] - edges[x];
            int h = rows[y + 1] - rows[y];
            uint8_t *cell = data + (y * OPD_COLS + x) * 12;
            unsigned count;

            if (w <= 0 || h <= 0 || edges[x + 1] > edges[OPD_COLS] ||
                rows[y + 1] > rows[OPD_ROWS]) {
                return;
            }
            double level = opd_level(s, edges[x], edges[x + 1], rows[y],
                                     rows[y + 1], edges[OPD_COLS], rows[OPD_ROWS]);
            count = MIN(w * h * 64, UINT16_MAX);
            stw_le_p(cell, count);
            stl_le_p(cell + 4, count * level);
            stl_le_p(cell + 8, opd_level_b(level));
        }
    }
    stw_le_p(data + OPD_KIND, 0x1000);
    address_space_write(&address_space_memory, 0x80000000u + result,
                        MEMTXATTRS_UNSPECIFIED, data, sizeof(data));
}

static void opd_done(void *opaque)
{
    CxdOpdState *s = opaque;
    uint32_t units = 0;

    for (int k = 0; k < OPD_NUNIT; k++) {
        if (R(opd_unit[k] + 8) & 0xFF) {
            R(opd_unit[k] + 4) |= 1;
            units |= 1u << k;
        }
    }
    if (s->still_grid && units == 0xf) {
        opd_grid(s);
    } else if (units == 0xb) {
        /* 40 is the reference illuminance for the synthetic scene.
         * Meter the original samples to avoid feeding the LUT back into AE. */
        if (s->optics && s->optics->develop && s->live_result) {
            a7r2_develop_exposure(s->optics->still,
                                  s->live_metering ? s->scale / 40.0 : 1.0);
        }
        if (s->live_grid || s->live_metering) {
            opd_windows(s);
            opd_live_grid(s);
        }
    }
    R(OPD_CTRL) &= ~OPD_START;
    trace_cxd_opd_done(units);
    opd_update(s);
}

/* unit index of a status/enable register, or -1 */
static int opd_unit_reg(hwaddr w, hwaddr *reg)
{
    for (int k = 0; k < OPD_NUNIT; k++) {
        if (w >= opd_unit[k] && w < opd_unit[k] + 0x10) {
            *reg = w - opd_unit[k];
            return k;
        }
    }
    return -1;
}

static bool opd_known(hwaddr w)
{
    hwaddr reg;

    return w <= OPD_CTRL || opd_unit_reg(w, &reg) >= 0 ||
           (w >= 0x1000 && w < 0x1800);
}

static uint64_t opd_read(void *opaque, hwaddr off, unsigned size)
{
    CxdOpdState *s = opaque;
    hwaddr w = off & ~3;
    unsigned sh = (off & 3) * 8;
    uint32_t v = R(w);

    if (!opd_known(w)) {
        qemu_log_mask(LOG_UNIMP, "cxd90014-opd: rd 0x%08" HWADDR_PRIx
                      " -> 0x%x\n", s->base + w, v);
    }
    return size == 4 ? v : (v >> sh) & ((1u << (size * 8)) - 1);
}

static void opd_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    CxdOpdState *s = opaque;
    hwaddr w = off & ~3, reg;
    unsigned sh = (off & 3) * 8;
    uint32_t m = size == 4 ? 0xFFFFFFFFu : ((1u << (size * 8)) - 1) << sh;
    uint32_t v = (uint32_t)val << sh;
    int k = opd_unit_reg(w, &reg);

    trace_cxd_opd_wr((uint32_t)(s->base + w), v, m);
    if (k >= 0 && reg == 0x04) {    /* status byte, W1C */
        R(w) &= ~(v & m & 0xFF);
        opd_update(s);
        return;
    }
    if (k >= 0 && reg == 0x08) {    /* enable byte */
        R(w) = (R(w) & ~(m & 0xFF)) | (v & m & 0xFF);
        opd_update(s);
        return;
    }
    if (w == OPD_CTRL) {
        bool was = R(w) & OPD_START;

        R(w) = (R(w) & ~m) | (v & m);
        if (!was && (R(w) & OPD_START)) {
            /* The next frame may use the other layout before completion. */
            s->live_layout = R(OPD_LAYOUT);
            s->live_windows = R(OPD_MODE) == 0 ? R(0x108c) : 0;
            if (s->optics && s->live_metering) {
                DeviceState *lens = s->optics->lens;
                s->scale = s->live_metering * a7r2_sensor_exposure(s->optics->sensor)
                           * (lens ? a5k_lens_transmission(lens) : 1.0);
            }
            s->live_result = R(OPD_MODE) == 0 ? R(OPD_RESULT) : 0;
            trace_cxd_opd_start(R(w), R(0x108), R(0x148), R(0x208),
                                R(0x308));
            timer_mod(s->done, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) +
                      (int64_t)s->start_us * SCALE_US);
        }
        return;
    }
    if (!opd_known(w)) {
        qemu_log_mask(LOG_UNIMP, "cxd90014-opd: wr 0x%08" HWADDR_PRIx
                      " = 0x%x (mask 0x%x)\n", s->base + w, v, m);
    }
    R(w) = (R(w) & ~m) | (v & m);
}

static const MemoryRegionOps opd_ops = {
    .read = opd_read,
    .write = opd_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
    .impl = { .min_access_size = 1, .max_access_size = 4 },
};

static void opd_reset(DeviceState *dev)
{
    CxdOpdState *s = CXD_OPD(dev);

    memset(s->r, 0, sizeof(s->r));
    s->live_windows = s->live_layout = s->live_result = 0;
    timer_del(s->done);
    opd_update(s);
}

void a7r2_opd_set_optics(DeviceState *dev, A7r2Optics *optics)
{
    CXD_OPD(dev)->optics = optics;
}

static void opd_init(Object *obj)
{
    CxdOpdState *s = CXD_OPD(obj);

    memory_region_init_io(&s->mr, obj, &opd_ops, s, "cxd90014-opd",
                          OPD_SIZE);
    sysbus_init_mmio(SYS_BUS_DEVICE(obj), &s->mr);
    for (int k = 0; k < OPD_NUNIT; k++) {
        sysbus_init_irq(SYS_BUS_DEVICE(obj), &s->irq[k]);
    }
    s->done = timer_new_ns(QEMU_CLOCK_VIRTUAL, opd_done, s);
    object_property_add_uint32_ptr(obj, "x-live-metering", &s->live_metering,
                                   OBJ_PROP_FLAG_READWRITE);
}

static const Property opd_props[] = {
    DEFINE_PROP_BOOL("still-grid", CxdOpdState, still_grid, false),
    DEFINE_PROP_BOOL("live-grid", CxdOpdState, live_grid, false),
    DEFINE_PROP_UINT32("live-metering", CxdOpdState, live_metering, 0),
    DEFINE_PROP_UINT64("base", CxdOpdState, base, 0xF3030000), /* log */
    /* hypothesis: completion delay, see header */
    DEFINE_PROP_UINT32("start-us", CxdOpdState, start_us, 1000),
};

static void opd_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    device_class_set_legacy_reset(dc, opd_reset);
    device_class_set_props(dc, opd_props);
}

static const TypeInfo opd_info = {
    .name = TYPE_CXD_OPD,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(CxdOpdState),
    .instance_init = opd_init,
    .class_init = opd_class_init,
};

/* Contrast model ported from Oein/a5000-emulator 05742f1 (GPL-2.0). */
/*
 * Contrast evaluation registers 0xF3021000..0xF3021357: nine windows of each
 * of three kinds (docs/RE/focus/0003).  Every window has a single-peak curve
 * over the lens position.  Word scale and meaning: [H].
 *
 * The scene is one flat subject, or with x-split two: x-subject left of that
 * percentage of the evaluated width and x-subject-right beyond it.  The body
 * programs the window rectangles at 0xF3020850 (docs/RE/focus/0004 section
 * 3.2), start in bits 29:16 and end in bits 13:0.  Not flipped [H].
 */
#define TYPE_CXD_AFE "cxd90014-afe"
OBJECT_DECLARE_SIMPLE_TYPE(CxdAfeState, CXD_AFE)

#define AFE_SIZE    0x358
#define AFE_FLOOR   0x400
#define AFE_PEAK    0x10000
#define AFE_RECTS   0xF3020850

struct CxdAfeState {
    SysBusDevice parent_obj;
    MemoryRegion mr;
    DeviceState *lens;
    uint32_t subject;           /* focus position of the sharp image */
    uint32_t subject_right, split;
};

/* Word index inside its window, or -1 for the global and tail words. */
static int afe_window_word(hwaddr off)
{
    if (off >= 0x250 && off < 0x34c) {
        return (off - 0x250) % 0x1c / 4;
    }
    if (off >= 0x10 && off < 0x250) {
        unsigned w = (off - 0x10) % 0xc0 / 4;

        return w < 18 ? w % 6 : (w - 18) % 10;
    }
    return -1;
}

static uint32_t afe_rect(hwaddr off)
{
    return address_space_ldl_le(&address_space_memory, AFE_RECTS + off,
                                MEMTXATTRS_UNSPECIFIED, NULL);
}

/* Horizontal range of the window that owns a contrast word. */
static uint32_t afe_window_x(hwaddr off)
{
    unsigned w, group;

    if (off >= 0x250) {
        return afe_rect(0x7c + (off - 0x250) / 0x1c * 8);       /* kind C */
    }
    group = (off - 0x10) / 0xc0 * 3;
    w = (off - 0x10) % 0xc0 / 4;
    return w < 18 ? afe_rect(0x0c + (group + w / 6) * 8) :      /* kind A */
                    afe_rect(0x50 + (group + (w - 18) / 10) * 4);
}

/* Share of a window that lies on the left subject. */
static double afe_left(CxdAfeState *s, hwaddr off)
{
    uint32_t full = afe_rect(4), x = afe_window_x(off);
    int first = extract32(full, 16, 14), last = extract32(full, 0, 14);
    int from = extract32(x, 16, 14), to = extract32(x, 0, 14);

    if (!s->split || last <= first || to <= from) {
        return 1.0;
    }
    return CLAMP((first + (last - first) * (double)s->split / 100 - from) /
                 (to - from), 0.0, 1.0);
}

static uint64_t afe_read(void *opaque, hwaddr off, unsigned size)
{
    CxdAfeState *s = opaque;
    int w = afe_window_word(off);

    if (!s->lens || w < 0 || w > 5) {
        return 0;
    }
    if (off == 0x10) {
        qemu_log_mask(LOG_UNIMP, "cxd90014-afe: contrast read t=%" PRId64
                      " ms\n", qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL));
    }
    if (w > 3) {
        return AFE_FLOOR;
    }
    double left = afe_left(s, off);

    return AFE_FLOOR + AFE_PEAK *
           (left * a5k_lens_contrast(s->lens, s->subject) +
            (1.0 - left) * a5k_lens_contrast(s->lens, s->subject_right));
}

static void afe_write(void *opaque, hwaddr off, uint64_t v, unsigned size)
{
    qemu_log_mask(LOG_UNIMP, "cxd90014-afe: wr 0x%" HWADDR_PRIx " = 0x%"
                  PRIx64 "\n", off, v);
}

static const MemoryRegionOps afe_ops = {
    .read = afe_read,
    .write = afe_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl = { .min_access_size = 4, .max_access_size = 4 },
};

static void afe_init(Object *obj)
{
    CxdAfeState *s = CXD_AFE(obj);

    memory_region_init_io(&s->mr, obj, &afe_ops, s, TYPE_CXD_AFE, AFE_SIZE);
    sysbus_init_mmio(SYS_BUS_DEVICE(obj), &s->mr);
    s->subject = s->subject_right = 0x4400;
    object_property_add_link(obj, "lens", "a5k-lens", (Object **)&s->lens,
                             object_property_allow_set_link,
                             OBJ_PROP_LINK_STRONG);
    object_property_add_uint32_ptr(obj, "x-subject", &s->subject,
                                   OBJ_PROP_FLAG_READWRITE);
    object_property_add_uint32_ptr(obj, "x-subject-right", &s->subject_right,
                                   OBJ_PROP_FLAG_READWRITE);
    object_property_add_uint32_ptr(obj, "x-split", &s->split,
                                   OBJ_PROP_FLAG_READWRITE);
}

static const TypeInfo afe_info = {
    .name = TYPE_CXD_AFE,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(CxdAfeState),
    .instance_init = afe_init,
};

static void opd_register(void)
{
    type_register_static(&afe_info);
    type_register_static(&opd_info);
}
type_init(opd_register)
