#ifndef ORION_LIMINE_H
#define ORION_LIMINE_H

#include "orion/types.h"

/*
 * Limine boot protocol — v12.x (official current release)
 *
 * Reference: limine-protocol/include/limine.h from Limine v12.9.6
 *
 * Memory ownership:
 *   - The limine_entry_point structure lives in the .limine_req ELF section.
 *   - Requests are delimited by LIMINE_REQUESTS_START_MARKER and
 *     LIMINE_REQUESTS_END_MARKER in the .limine_req section.
 *   - Limine scans this section, processes each request, and fills in
 *     the response pointer.
 *   - The kernel reads responses after boot; Limine owns response memory.
 */

/* Common magic used in every request ID (2 x uint64_t) */
#define LIMINE_COMMON_MAGIC_0 0xc7b1dd30df4c8b88ULL
#define LIMINE_COMMON_MAGIC_1 0x0a82e883a194f07bULL

/* Request ID macro: { common0, common1, id_part1, id_part2 } */
#define LIMINE_REQUEST_ID(p1, p2) \
    { LIMINE_COMMON_MAGIC_0, LIMINE_COMMON_MAGIC_1, (p1), (p2) }

/* Requests start / end markers (placed around the requests array) */
#define LIMINE_REQUESTS_START_MARKER \
    { 0xf6b8f4b39de7d1aeULL, 0xfab91a6940fcb9cfULL, \
      0x785c6ed015d3e316ULL, 0x181e920a7852b9d9ULL }
#define LIMINE_REQUESTS_END_MARKER \
    { 0xadc0e0531bb10d03ULL, 0x9572709f31764c62ULL }

/* Base revision macro */
#define LIMINE_BASE_REVISION(N) \
    { 0xf9562b2d5c95a6c8ULL, 0x6a7b384944536bdcULL, (N) }

/* Request revision (use 0 for all we request) */
#define LIMINE_REQUEST_REVISION 0

/* ------------------------------------------------------------------ */
/* Individual request IDs                                             */
/* ------------------------------------------------------------------ */

#define LIMINE_FRAMEBUFFER_REQUEST_ID \
    LIMINE_REQUEST_ID(0x9d5827dcd881dd75ULL, 0xa3148604f6fab11bULL)
#define LIMINE_FRAMEBUFFER_REVISION 0

#define LIMINE_MEMMAP_REQUEST_ID \
    LIMINE_REQUEST_ID(0x67cf3d9d378a806fULL, 0xe304acdfc50c3c62ULL)
#define LIMINE_MEMMAP_REVISION 0

#define LIMINE_RSDP_REQUEST_ID \
    LIMINE_REQUEST_ID(0xc5e77b6b397e7b43ULL, 0x27637845accdcf3cULL)
#define LIMINE_RSDP_REVISION 0

#define LIMINE_FIRMWARE_TYPE_REQUEST_ID \
    LIMINE_REQUEST_ID(0x8c2f75d90bef28a8ULL, 0x7045a4688eac00c3ULL)
#define LIMINE_FIRMWARE_TYPE_REVISION 0

#define LIMINE_ENTRY_POINT_REQUEST_ID \
    LIMINE_REQUEST_ID(0x13d86c035a1cd3e1ULL, 0x2b0caa89d8f3026aULL)
#define LIMINE_ENTRY_POINT_REVISION 0

#define LIMINE_HHDM_REQUEST_ID \
    LIMINE_REQUEST_ID(0x48dcf1cb8ad2b852ULL, 0x63984e959a98244bULL)
#define LIMINE_HHDM_REVISION 0

struct limine_hhdm_response {
    uint64_t revision;
    uint64_t offset;
};

/* ------------------------------------------------------------------ */
/* Generic request structure                                          */
/* ------------------------------------------------------------------ */

struct limine_request {
    uint64_t id[4];           /* Request ID (4 x uint64_t) */
    uint64_t revision;        /* Request revision */
    void *response;           /* Filled in by Limine */
};

/* ------------------------------------------------------------------ */
/* Entry point                                                        */
/* ------------------------------------------------------------------ */

/* Limine calls this as the kernel entry point.
 * No arguments are passed; the kernel finds its requests via the
 * .limine_req section marker symbols. */
typedef void (*limine_entry_point_t)(void);

struct limine_entry_point_response {
    uint64_t revision;
};

struct limine_entry_point_request {
    uint64_t id[4];
    uint64_t revision;
    struct limine_entry_point_response *response;
    limine_entry_point_t entry;
};

/* ------------------------------------------------------------------ */
/* Framebuffer                                                        */
/* ------------------------------------------------------------------ */

struct limine_framebuffer {
    void *address;            /* Physical address of framebuffer */
    uint64_t width;
    uint64_t height;
    uint64_t pitch;           /* Bytes per row */
    uint16_t bpp;
    uint8_t  memory_model;
    uint8_t  red_mask_size;
    uint8_t  red_mask_shift;
    uint8_t  green_mask_size;
    uint8_t  green_mask_shift;
    uint8_t  blue_mask_size;
    uint8_t  blue_mask_shift;
    uint8_t  unused[7];
    uint64_t edid_size;
    void *edid;
    /* Response revision 1 */
    uint64_t mode_count;
    void **modes;
} __attribute__((packed));

struct limine_framebuffer_response {
    uint64_t revision;
    uint64_t framebuffer_count;
    struct limine_framebuffer **framebuffers;
};

struct limine_framebuffer_request {
    uint64_t id[4];
    uint64_t revision;
    struct limine_framebuffer_response *response;
};

/* ------------------------------------------------------------------ */
/* Memory map                                                         */
/* ------------------------------------------------------------------ */

struct limine_memmap_entry {
    uint64_t base;
    uint64_t length;
    uint64_t type;
} __attribute__((packed));

#define LIMINE_MEMMAP_USABLE                 0
#define LIMINE_MEMMAP_RESERVED               1
#define LIMINE_MEMMAP_ACPI_RECLAIMABLE       2
#define LIMINE_MEMMAP_ACPI_NVS               3
#define LIMINE_MEMMAP_BAD_MEMORY             4
#define LIMINE_MEMMAP_BOOTLOADER_RECLAIMABLE 5
#define LIMINE_MEMMAP_EXECUTABLE_AND_MODULES 6
#define LIMINE_MEMMAP_FRAMEBUFFER            7
#define LIMINE_MEMMAP_RESERVED_MAPPED        8

struct limine_memmap_response {
    uint64_t revision;
    uint64_t entry_count;
    struct limine_memmap_entry **entries;
};

struct limine_memmap_request {
    uint64_t id[4];
    uint64_t revision;
    struct limine_memmap_response *response;
};

/* ------------------------------------------------------------------ */
/* RSDP (ACPI)                                                        */
/* ------------------------------------------------------------------ */

struct limine_rsdp_response {
    uint64_t revision;
    void *address;
};

struct limine_rsdp_request {
    uint64_t id[4];
    uint64_t revision;
    struct limine_rsdp_response *response;
};

/* ------------------------------------------------------------------ */
/* Firmware type                                                      */
/* ------------------------------------------------------------------ */

#define LIMINE_FIRMWARE_TYPE_X86BIOS 0
#define LIMINE_FIRMWARE_TYPE_EFI32   1
#define LIMINE_FIRMWARE_TYPE_EFI64   2
#define LIMINE_FIRMWARE_TYPE_SBI     3

struct limine_firmware_type_response {
    uint64_t revision;
    uint64_t firmware_type;
};

struct limine_firmware_type_request {
    uint64_t id[4];
    uint64_t revision;
    struct limine_firmware_type_response *response;
};

/* ------------------------------------------------------------------ */
/* Symbols exported by the linker script                              */
/* ------------------------------------------------------------------ */

/* These delimit the requests array in the .limine_req section */
extern uint64_t __limine_requests_start[];
extern uint64_t __limine_requests_end[];

#endif /* ORION_LIMINE_H */