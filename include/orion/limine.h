#ifndef ORION_LIMINE_H
#define ORION_LIMINE_H

#include "orion/types.h"

/*
 * Limine boot protocol structures.
 * Follows the official Limine boot protocol (limine-boot-protocol.h).
 *
 * Memory ownership:
 *   - The limine_entry_point structure lives in the .limine_req ELF section.
 *   - Limine fills in response pointers after parsing the requests array.
 *   - The kernel reads responses after boot; Limine owns the response memory.
 */

/* Entry point magic / revision */
#define LIMINE_ENTRY_POINT_MAGIC    0xc7b1dd30df4c4b88ULL
#define LIMINE_ENTRY_POINT_REVISION 0

/* Request IDs */
#define LIMINE_ENTRY_POINT_REQUEST      0
#define LIMINE_FRAMEBUFFER_REQUEST      1
#define LIMINE_FIRMWARE_TYPE_REQUEST    2
#define LIMINE_MEMMAP_REQUEST           3
#define LIMINE_KERNEL_FILE_REQUEST      4
#define LIMINE_MODULE_REQUEST           5
#define LIMINE_RSDP_REQUEST             6
#define LIMINE_SMP_REQUEST              7

/* Request revisions */
#define LIMINE_FRAMEBUFFER_REVISION    0
#define LIMINE_MEMMAP_REVISION         0
#define LIMINE_RSDP_REVISION           0

/* The entry point structure, placed in the .limine_req section */
struct limine_entry_point {
    uint64_t magic;
    uint64_t revision;
    struct limine_entry_point_request **requests;
    struct limine_entry_point_response *response;
};

/* Individual request */
struct limine_entry_point_request {
    uint64_t id;
    uint64_t revision;
    void *response;          /* Filled by Limine */
};

/* Response from Limine (general) */
struct limine_entry_point_response {
    uint64_t revision;
    uint64_t entry_point;
};

/* Framebuffer */
struct limine_framebuffer {
    uint64_t address;        /* Physical address of framebuffer */
    uint64_t width;
    uint64_t height;
    uint64_t pitch;          /* Bytes per row */
    uint16_t bpp;            /* Bits per pixel */
    uint8_t  memory_model;
    uint8_t  red_mask_size;
    uint8_t  red_mask_shift;
    uint8_t  green_mask_size;
    uint8_t  green_mask_shift;
    uint8_t  blue_mask_size;
    uint8_t  blue_mask_shift;
} __attribute__((packed));

struct limine_framebuffer_response {
    uint64_t revision;
    uint64_t count;
    struct limine_framebuffer **framebuffers;
};

/* Memory map */
struct limine_memmap_entry {
    uint64_t base;
    uint64_t length;
    uint64_t type;           /* LIMINE_MEMMAP_USABLE, etc. */
} __attribute__((packed));

#define LIMINE_MEMMAP_USABLE       0
#define LIMINE_MEMMAP_RESERVED     1
#define LIMINE_MEMMAP_ACPI_RECLAIM 2
#define LIMINE_MEMMAP_ACPI_NVS     3
#define LIMINE_MEMMAP_BAD_MEMORY   4

struct limine_memmap_response {
    uint64_t revision;
    uint64_t entry_count;
    struct limine_memmap_entry **entries;
};

/* RSDP (ACPI) */
struct limine_rsdp_response {
    uint64_t revision;
    void *address;
};

#endif /* ORION_LIMINE_H */