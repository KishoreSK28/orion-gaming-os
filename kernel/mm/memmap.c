/* Memory map validation and reporting — Phase 2.1
 *
 * Parses and validates the Limine memory map response.
 */

#include "orion/mm/memmap.h"
#include "orion/lib/num.h"
#include "orion/drivers/serial.h"

const char *memmap_type_name(uint64_t type) {
    switch (type) {
        case LIMINE_MEMMAP_USABLE:                 return "USABLE";
        case LIMINE_MEMMAP_RESERVED:               return "RESERVED";
        case LIMINE_MEMMAP_ACPI_RECLAIMABLE:       return "ACPI_RECLAIMABLE";
        case LIMINE_MEMMAP_ACPI_NVS:               return "ACPI_NVS";
        case LIMINE_MEMMAP_BAD_MEMORY:             return "BAD_MEMORY";
        case LIMINE_MEMMAP_BOOTLOADER_RECLAIMABLE: return "BOOTLOADER_RECLAIMABLE";
        case LIMINE_MEMMAP_EXECUTABLE_AND_MODULES: return "EXECUTABLE_AND_MODULES";
        case LIMINE_MEMMAP_FRAMEBUFFER:            return "FRAMEBUFFER";
        case LIMINE_MEMMAP_RESERVED_MAPPED:        return "RESERVED_MAPPED";
        default:                                   return "UNKNOWN";
    }
}

static bool add_overflow_check(uint64_t base, uint64_t length, uint64_t *out) {
    return __builtin_add_overflow(base, length, out);
}

static void put_uint64_hex(uint64_t val) {
    serial_puts("0x");
    num_print_hex64(val);
}

static void validate_entry(const struct limine_memmap_entry *entry,
                           uint64_t index,
                           struct memmap_entry_result *result) {
    result->index = index;
    result->valid = false;
    result->error_code = MEMMAP_OK;
    result->usable = false;
    result->base = 0;
    result->length = 0;
    result->end = 0;
    result->type = 0;

    if (!entry) {
        result->error_code = MEMMAP_ERR_NULL_ENTRY;
        return;
    }

    volatile uint64_t *ew = (volatile uint64_t *)entry;
    result->base = ew[0];
    result->length = ew[1];
    result->type = ew[2];

    if (result->length == 0) {
        result->error_code = MEMMAP_ERR_ZERO_LENGTH;
        return;
    }

    if (add_overflow_check(result->base, result->length, &result->end)) {
        result->error_code = MEMMAP_ERR_OVERFLOW;
        return;
    }

    result->valid = true;

    if (result->type == LIMINE_MEMMAP_USABLE) {
        result->usable = true;
    }
}

int memmap_validate(const struct limine_memmap_response *resp,
                    struct memmap_validation_result *result) {
    /* Save result pointer immediately, before any function calls */
    struct memmap_validation_result *r = result;

    volatile uint64_t *rw = (volatile uint64_t *)resp;
    uint64_t entry_count = rw[1];
    volatile uint64_t entries_array_addr = rw[2];

    r->entry_count = entry_count;
    r->valid_count = 0;
    r->usable_count = 0;
    r->total_usable_bytes = 0;
    r->has_overlap = false;
    r->results = NULL;
    r->results_allocated = false;
    r->overall_code = MEMMAP_OK;

    if (entry_count == 0) {
        r->overall_code = MEMMAP_ERR_ZERO_ENTRIES;
        return MEMMAP_ERR_ZERO_ENTRIES;
    }

    if (!entries_array_addr) {
        r->overall_code = MEMMAP_ERR_NULL_ENTRY;
        return MEMMAP_ERR_NULL_ENTRY;
    }

    #define ORION_MAX_MEMMAP_ENTRIES 128
    static struct memmap_entry_result static_results[ORION_MAX_MEMMAP_ENTRIES];

    uint64_t count = entry_count;
    if (count > ORION_MAX_MEMMAP_ENTRIES) {
        count = ORION_MAX_MEMMAP_ENTRIES;
    }

    r->results = static_results;
    r->results_allocated = false;

    for (uint64_t i = 0; i < count; i++) {
        volatile uint64_t *entry_ptr_addr =
            (volatile uint64_t *)(entries_array_addr + i * 8);
        volatile uint64_t entry_ptr_val = *entry_ptr_addr;
        volatile uint64_t *entry_ptr = (volatile uint64_t *)entry_ptr_val;
        const struct limine_memmap_entry *entry =
            (const struct limine_memmap_entry *)entry_ptr;
        validate_entry(entry, i, &r->results[i]);

        if (r->results[i].valid) {
            r->valid_count++;
            if (r->results[i].usable) {
                r->usable_count++;
                r->total_usable_bytes += r->results[i].length;
            }
        }
    }

    /* Overlap detection for usable entries (O(n^2)) */
    for (uint64_t i = 0; i < count; i++) {
        if (!r->results[i].valid || !r->results[i].usable) {
            continue;
        }
        uint64_t base_i = r->results[i].base;
        uint64_t end_i = r->results[i].end;
        for (uint64_t j = i + 1; j < count; j++) {
            if (!r->results[j].valid || !r->results[j].usable) {
                continue;
            }
            uint64_t base_j = r->results[j].base;
            uint64_t end_j = r->results[j].end;
            if (base_i < end_j && base_j < end_i) {
                r->has_overlap = true;
                r->overall_code = MEMMAP_ERR_OVERLAP;
            }
        }
    }

    return r->overall_code;
}

void memmap_validation_result_free(struct memmap_validation_result *result) {
    (void)result;
    /* No dynamic allocation used currently; static array in memmap_validate */
}

void memmap_entry_report_serial(const struct memmap_entry_result *entry) {
    if (!entry) {
        return;
    }
    serial_puts("  [");
    num_print_dec64(entry->index);
    serial_puts("] base=");
    put_uint64_hex(entry->base);
    serial_puts(" len=");
    put_uint64_hex(entry->length);
    serial_puts(" end=");
    put_uint64_hex(entry->end);
    serial_puts(" type=");
    serial_puts(memmap_type_name(entry->type));
    serial_puts(" valid=");
    serial_puts(entry->valid ? "yes" : "no");
    if (entry->valid) {
        serial_puts(" usable=");
        serial_puts(entry->usable ? "yes" : "no");
        if (entry->error_code != MEMMAP_OK) {
            serial_puts(" err=");
            num_print_dec64(entry->error_code);
        }
    }
    serial_putc('\n');
}

void memmap_report_serial(const struct memmap_validation_result *result) {
    if (!result) {
        return;
    }
    serial_puts("=== Memory Map Validation Report ===\n");
    serial_puts("Total entries: ");
    num_print_dec64(result->entry_count);
    serial_putc('\n');
    serial_puts("Valid entries: ");
    num_print_dec64(result->valid_count);
    serial_putc('\n');
    serial_puts("Usable entries: ");
    num_print_dec64(result->usable_count);
    serial_putc('\n');
    serial_puts("Total usable bytes: ");
    put_uint64_hex(result->total_usable_bytes);
    serial_putc('\n');
    serial_puts("Overlap detected: ");
    serial_puts(result->has_overlap ? "YES" : "no");
    serial_putc('\n');
    serial_puts("Overall result: ");
    num_print_dec64(result->overall_code);
    serial_putc('\n');
    serial_puts("--- Entry Details ---\n");
    for (uint64_t i = 0; i < result->valid_count; i++) {
        memmap_entry_report_serial(&result->results[i]);
    }
    serial_puts("=== End Report ===\n");
}