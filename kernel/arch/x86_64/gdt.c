/* ORION x86_64 GDT and 64-bit TSS implementation */

#include "orion/arch/x86_64/gdt.h"

struct __attribute__((packed)) gdt_entry {
    uint16_t limit_low;
    uint16_t base_low;
    uint8_t  base_mid;
    uint8_t  access;
    uint8_t  granularity;
    uint8_t  base_high;
};

struct __attribute__((packed)) gdt_tss_entry {
    uint16_t limit_low;
    uint16_t base_low;
    uint8_t  base_mid;
    uint8_t  access;
    uint8_t  granularity;
    uint8_t  base_high;
    uint32_t base_upper;
    uint32_t reserved;
};

struct __attribute__((packed)) tss64 {
    uint32_t reserved0;
    uint64_t rsp0;
    uint64_t rsp1;
    uint64_t rsp2;
    uint64_t reserved1;
    uint64_t ist1;
    uint64_t ist2;
    uint64_t ist3;
    uint64_t ist4;
    uint64_t ist5;
    uint64_t ist6;
    uint64_t ist7;
    uint64_t reserved2;
    uint16_t reserved3;
    uint16_t iopb_offset;
};

struct __attribute__((packed)) gdt_ptr {
    uint16_t limit;
    uint64_t base;
};

struct __attribute__((packed)) gdt_table {
    struct gdt_entry     null_desc;
    struct gdt_entry     kernel_code;
    struct gdt_entry     kernel_data;
    struct gdt_entry     user_code;
    struct gdt_entry     user_data;
    struct gdt_tss_entry tss;
};

extern void gdt_flush(const void *gdtr, uint16_t cs, uint16_t ds, uint16_t tss);

static struct gdt_table gdt __attribute__((aligned(16)));
static struct tss64 tss __attribute__((aligned(16)));
static uint8_t df_ist1_stack[8192] __attribute__((aligned(16)));
static bool ready = false;

static struct gdt_entry make_seg(uint8_t access, uint8_t gran) {
    struct gdt_entry e;
    e.limit_low   = 0;
    e.base_low    = 0;
    e.base_mid    = 0;
    e.access      = access;
    e.granularity = gran;
    e.base_high   = 0;
    return e;
}

static void write_tss_desc(struct gdt_tss_entry *desc, uint64_t base, uint32_t limit) {
    desc->limit_low   = (uint16_t)(limit & 0xFFFFU);
    desc->base_low    = (uint16_t)(base & 0xFFFFULL);
    desc->base_mid    = (uint8_t)((base >> 16) & 0xFFULL);
    desc->access      = 0x89U; /* Present, DPL=0, Available 64-bit TSS */
    desc->granularity = (uint8_t)((limit >> 16) & 0x0FU);
    desc->base_high   = (uint8_t)((base >> 24) & 0xFFULL);
    desc->base_upper  = (uint32_t)((base >> 32) & 0xFFFFFFFFULL);
    desc->reserved    = 0;
}

void gdt_init(void) {
    uint8_t *p = (uint8_t *)&tss;
    for (size_t i = 0; i < sizeof(tss); i++) {
        p[i] = 0;
    }

    tss.ist1 = (uint64_t)(df_ist1_stack + sizeof(df_ist1_stack));
    tss.iopb_offset = (uint16_t)sizeof(struct tss64);

    gdt.null_desc   = make_seg(0x00, 0x00);
    gdt.kernel_code = make_seg(0x9A, 0x20); /* Ring 0, 64-bit code (0x08) */
    gdt.kernel_data = make_seg(0x92, 0x00); /* Ring 0, data (0x10) */
    gdt.user_code   = make_seg(0xFA, 0x20); /* Ring 3, 64-bit code (0x18 | 3 = 0x1B) */
    gdt.user_data   = make_seg(0xF2, 0x00); /* Ring 3, data (0x20 | 3 = 0x23) */

    write_tss_desc(&gdt.tss, (uint64_t)&tss, (uint32_t)(sizeof(struct tss64) - 1));

    struct gdt_ptr gdtr;
    gdtr.limit = (uint16_t)(sizeof(struct gdt_table) - 1);
    gdtr.base  = (uint64_t)&gdt;

    gdt_flush(&gdtr, GDT_SEL_KERNEL_CODE, GDT_SEL_KERNEL_DATA, GDT_SEL_TSS);
    ready = true;
}

void gdt_set_kernel_stack(uint64_t rsp0) {
    tss.rsp0 = rsp0;
}

bool gdt_is_ready(void) {
    return ready;
}
