/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Read-only observations of ILCE-7RM2 4.01 av-cam. See docs/OPTICS.md. */
#include <glib.h>
#include <qemu-plugin.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;

static const struct {
    uint32_t pc;
    const char *name;
} sites[] = {
    { 0x43713fdc, "zpd-start" },
    { 0x43714174, "zpd-out" },
    { 0x437141c8, "zpd-status" },
    { 0x4354a288, "decision" },
    { 0x4398c2a4, "lens-params" },
    { 0x43988da4, "lens-request" },
    { 0x43be26d0, "lens-classify" },
    { 0x43be2602, "lens-rejected" },
    { 0x43be2614, "lens-lookup" },
    { 0x43be266e, "lens-profile" },
    { 0x43be2674, "lens-profile-flag" },
    { 0x43988dd6, "lens-state" },
    { 0x43988ca0, "lens-dispatch" },
    { 0x4398b570, "profile-read" },
    { 0x4398b650, "profile-reply" },
    { 0x4398896c, "lens-header" },
    { 0x439889b4, "lens-accepted" },
    { 0x437e4758, "phase-publish" },
    { 0x437e476a, "phase-state" },
    { 0x437e4a3c, "phase-input" },
    { 0x437e4a42, "phase-flag" },
    { 0x437e4a50, "phase-ready" },
    { 0x4354a420, "ready-check" },
    { 0x4354b032, "early-zero" },
    { 0x4354a4c6, "selector" },
    { 0x437e4a2a, "phase-disable" },
    { 0x437e4f1c, "phase-enable" },
    { 0x437e4ca8, "phase-enabled" },
    { 0x437e4cfc, "phase-schedule" },
    { 0x437da430, "frame-poll" },
    { 0x4398988a, "frame-source" },
    { 0x437da454, "frame-header" },
    { 0x437da45c, "frame-publish" },
    { 0x437da46a, "frame-repeat" },
    { 0x437da4a0, "window-request" },
    { 0x437da4b8, "window-flag" },
    { 0x437da5b2, "window-source" },
    { 0x437da5ba, "window-index" },
    { 0x437da5f0, "window-unavailable" },
    { 0x4354a5a0, "frame-check" },
    { 0x4354a652, "window" },
    { 0x4354a6be, "valid-count" },
    { 0x4354a80a, "scanless" },
    { 0x4354ad80, "ympc" },
    { 0x4354ada2, "cpeak" },
    { 0x4354adc2, "csum" },
    { 0x4354ade6, "gain" },
    { 0x4354ae04, "reject" },
    { 0x4354ae36, "final" },
    { 0x4354ae50, "candidate" },
    { 0x4354af3e, "empty-windows" },
    { 0x4354b018, "output" },
    { 0x4354b088, "exit" },
    { 0x437d8648, "one-move-check" },
};

static const char *names[] = { "r0", "r1", "r2", "r3", "r4", "r5", "r8", "lr" };
typedef struct {
    struct qemu_plugin_register *reg[G_N_ELEMENTS(names)];
    unsigned count[G_N_ELEMENTS(sites)];
    uint32_t previous[G_N_ELEMENTS(sites)];
} CPUTrace;

static CPUTrace traces[4];

/* The shared AIF setter is used by other units too. Only report writes
 * of the observed ZPD pattern-0 address. It is an AXI bus value. */
static void destination(unsigned cpu, qemu_plugin_meminfo_t info,
                        uint64_t addr, void *arg)
{
    static unsigned hits[4];
    if (cpu < G_N_ELEMENTS(hits) && qemu_plugin_mem_size_shift(info) == 2 &&
        qemu_plugin_mem_get_value(info).data.u32 == 0xfff82700 &&
        hits[cpu]++ < 8) {
        struct qemu_plugin_hwaddr *hw = qemu_plugin_get_hwaddr(info, addr);
        if (hw) {
            fprintf(stderr, "focus cpu=%u event=zpd-dma reg=%08x bus=fff82700\n",
                    cpu, (uint32_t)qemu_plugin_hwaddr_phys_addr(hw));
        }
    }
}

static void init_cpu(qemu_plugin_id_t id, unsigned cpu)
{
    if (cpu >= G_N_ELEMENTS(traces)) {
        return;
    }
    GArray *regs = qemu_plugin_get_registers();
    for (unsigned i = 0; i < regs->len; i++) {
        qemu_plugin_reg_descriptor r = g_array_index(regs, qemu_plugin_reg_descriptor, i);
        for (unsigned j = 0; j < G_N_ELEMENTS(names); j++) {
            if (!strcmp(r.name, names[j])) {
                traces[cpu].reg[j] = r.handle;
            }
        }
    }
    g_array_free(regs, TRUE);
}

static void observe(unsigned cpu, void *arg)
{
    if (cpu >= G_N_ELEMENTS(traces)) {
        return;
    }
    CPUTrace *s = &traces[cpu];
    unsigned site = GPOINTER_TO_UINT(arg);
    unsigned n = ++s->count[site];

    /* Keep continuous preview bounded while showing changes at startup. */
    bool track_changes = sites[site].pc == 0x4354a4c6 ||
                         sites[site].pc == 0x437e4758 ||
                         sites[site].pc == 0x437e4a3c ||
                         sites[site].pc == 0x437e4a42 ||
                         sites[site].pc == 0x437e4a50 ||
                         sites[site].pc == 0x4354a420 ||
                         sites[site].pc == 0x4354a288;
    bool sample = n <= 32 || n % 128 == 0;
    if (!sample && !track_changes) {
        return;
    }
    GString *line = NULL;
    GByteArray *buf = g_byte_array_sized_new(32);
    uint32_t descriptor = 0;
    uint32_t path = 0;
    for (unsigned j = 0; j < G_N_ELEMENTS(names); j++) {
        uint32_t v;
        g_byte_array_set_size(buf, 0);
        if (s->reg[j] && qemu_plugin_read_register(s->reg[j], buf) == 4) {
            memcpy(&v, buf->data, 4);
            if (j == 0 && track_changes) {
                if (!sample && v == s->previous[site]) {
                    break;
                }
                s->previous[site] = v;
                sample = true;
            }
            if (!line && sample) {
                line = g_string_new(NULL);
                g_string_printf(line, "focus cpu=%u pc=%08x event=%s n=%u",
                                cpu, sites[site].pc, sites[site].name, n);
            }
            if (line) {
                g_string_append_printf(line, " %s=%08x", names[j], GUINT32_FROM_LE(v));
            }
            if (j == 1 && sites[site].pc == 0x43be26d0) {
                descriptor = GUINT32_FROM_LE(v);
            }
            if (j == 1 && sites[site].pc == 0x4398b570) {
                path = GUINT32_FROM_LE(v);
            }
        }
    }
    if (line) {
        /* Only inspect the lens descriptor in the 4.01 guest RAM window. */
        if (descriptor >= 0x40000000 && descriptor <= 0x80000000 - 27 &&
            qemu_plugin_read_memory_vaddr(descriptor, buf, 27)) {
            g_string_append(line, " lens-info=");
            for (unsigned j = 0; j < 27; j++) {
                g_string_append_printf(line, "%02x", buf->data[j]);
            }
        }
        if (path >= 0x40000000 && path <= 0x80000000 - 64 &&
            qemu_plugin_read_memory_vaddr(path, buf, 64)) {
            g_string_append(line, " path=");
            for (unsigned j = 0; j < 64 && g_ascii_isprint(buf->data[j]); j++) {
                g_string_append_c(line, buf->data[j]);
            }
        }
        fprintf(stderr, "%s\n", line->str);
        g_string_free(line, TRUE);
    }
    g_byte_array_unref(buf);
}

static void translate(qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
    uint64_t start = qemu_plugin_tb_vaddr(tb);
    if (!((start >= 0x43b88000 && start < 0x43b89000) ||
          (start >= 0x43988000 && start < 0x4398a000) ||
          (start >= 0x4398b000 && start < 0x4398d000) ||
          (start >= 0x43be2000 && start < 0x43be3000) ||
          (start >= 0x43713000 && start < 0x43715000) ||
          (start >= 0x437d8000 && start < 0x437d9000) ||
          (start >= 0x437da000 && start < 0x437db000) ||
          (start >= 0x437e4000 && start < 0x437e5000) ||
          (start >= 0x4354a000 && start < 0x4354b100))) {
        return;
    }
    for (size_t i = 0; i < qemu_plugin_tb_n_insns(tb); i++) {
        struct qemu_plugin_insn *insn = qemu_plugin_tb_get_insn(tb, i);
        uint64_t pc = qemu_plugin_insn_vaddr(insn);
        if (pc == 0x43b88cce) {
            qemu_plugin_register_vcpu_mem_cb(insn, destination,
                QEMU_PLUGIN_CB_NO_REGS, QEMU_PLUGIN_MEM_W, NULL);
        }
        for (unsigned j = 0; j < G_N_ELEMENTS(sites); j++) {
            if (pc == sites[j].pc) {
                qemu_plugin_register_vcpu_insn_exec_cb(insn, observe,
                    QEMU_PLUGIN_CB_R_REGS, GUINT_TO_POINTER(j));
            }
        }
    }
}

QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id,
                                          const qemu_info_t *info,
                                          int argc, char **argv)
{
    if (!info->system_emulation || strcmp(info->target_name, "arm") || argc) {
        return -1;
    }
    qemu_plugin_register_vcpu_init_cb(id, init_cpu);
    qemu_plugin_register_vcpu_tb_trans_cb(id, translate);
    return 0;
}
