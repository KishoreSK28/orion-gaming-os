#ifndef ORION_MM_MEMMAP_H
#define ORION_MM_MEMMAP_H

#include "orion/types.h"
#include "orion/limine.h"

/*
 * Memory map validation and reporting — Phase 2.1
 *
 * Memory ownership:
 *   - The limine_memmap_response and its entries are owned by Limine.
 *   - The kernel reads them after boot; the kernel does not modify them.
 *   - Response memory is valid for the lifetime of the boot process
 *     (until the kernel installs its own paging in Phase 2.2+).
 *
 * Validation rules:
 *   1. Response pointer must be non-NULL.
 *   2. Every entry pointer in the entries array must be non-NULL.
 *   3. base + length must not overflow uint64_t.
 *   4. length must be > 0.
 *   5. Entries must not overlap (any two usable entries).
 *   6. Unknown type values are preserved, not treated as usable.
 */

/* Validation result codes */
#define MEMMAP_OK                   0
#define MEMMAP_ERR_NULL_RESPONSE   -1
#define MEMMAP_ERR_ZERO_ENTRIES    -2
#define MEMMAP_ERR_NULL_ENTRY      -3
#define MEMMAP_ERR_OVERFLOW        -4
#define MEMMAP_ERR_ZERO_LENGTH     -5
#define MEMMAP_ERR_OVERLAP         -6

/* Per-entry validation result */
struct memmap_entry_result {
    uint64_t index;         /* Entry index in the array */
    bool   valid;           /* Individual entry passed all checks */
    int    error_code;      /* MEMMAP_ERR_* if invalid */
    bool   usable;          /* Entry is LIMINE_MEMMAP_USABLE and valid */
    uint64_t base;          /* Entry base address */
    uint64_t length;        /* Entry length in bytes */
    uint64_t end;           /* base + length (only if no overflow) */
    uint64_t type;          /* Entry type */
};

/* Overall validation result */
struct memmap_validation_result {
    int    overall_code;           /* MEMMAP_OK or first MEMMAP_ERR_* */
    uint64_t entry_count;          /* Number of entries in the map */
    uint64_t valid_count;          /* Number of individually valid entries */
    uint64_t usable_count;         /* Number of valid usable entries */
    uint64_t total_usable_bytes;   /* Sum of usable entry lengths (overflow-safe) */
    bool   has_overlap;            /* True if any two usable entries overlap */
    struct memmap_entry_result *results; /* Per-entry results (indexed by entry) */
    bool   results_allocated;      /* True if results array was allocated */
};

/*
 * Validate a Limine memory map response.
 *
 * Returns MEMMAP_OK on success, or a MEMMAP_ERR_* code on failure.
 * On success, populates *result with per-entry details and totals.
 * On failure, populates *result as far as possible before the error.
 *
 * The caller owns the results array if results_allocated is true
 * and must free it (or the kernel must not leak it).
 */
int memmap_validate(const struct limine_memmap_response *resp,
                    struct memmap_validation_result *result);

/*
 * Free any resources allocated by memmap_validate.
 */
void memmap_validation_result_free(struct memmap_validation_result *result);

/*
 * Print a summary of the validation result to the serial console.
 * Safe to call only after serial_init().
 */
void memmap_report_serial(const struct memmap_validation_result *result);

/*
 * Print a single entry's details to the serial console.
 */
void memmap_entry_report_serial(const struct memmap_entry_result *entry);

/*
 * Convert a memory map type value to a human-readable string.
 * Returns a static string; caller must not modify or free.
 */
const char *memmap_type_name(uint64_t type);

#endif /* ORION_MM_MEMMAP_H */