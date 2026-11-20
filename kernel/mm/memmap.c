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

    serial_puts("memmap_validate: hello\n");

    volatile uint64_t *rw = (volatile uint64_t *)resp;
    uint64_t entry_count = rw[1];
    volatile uint64_t entries_array_addr = rw[2];

    serial_puts("memmap_validate: entry_count=");
    num_print_dec64(entry_count);
    serial_putc('\n');
    serial_puts("memmap_validate: entries_array_addr=");
    put_uint64_hex(entries_array_addr);
    serial_putc('\n');

    serial_puts("memmap_validate: about to write entry_count\n");
    r->entry_count = entry_count;
    r->valid_count = 0;
    r->usable_count = 0;
    r->total_usable_bytes = 0;
    r->has_overlap = false;
    r->results = NULL;
    r->results_allocated = false;

    if (entry_count == 0) {
        r->overall_code = MEMMAP_ERR_ZERO_ENTRIES;
        return MEMMAP_ERR_ZERO_ENTRIES;
    }

    if (!entries_array_addr) {
        r->overall_code = MEMMAP_ERR_NULL_ENTRY;
        return MEMMAP_ERR_NULL_ENTRY;
    }

    #define ORION_MAX_MEMMAP_ENTRIES 128
    struct memmap_entry_result static_results[ORION_MAX_MEMMAP_ENTRIES];

    uint64_t count = entry_count;
    if (count > ORION_MAX_MEMMAP_ENTRIES) {
        count = ORION_MAX_MEMMAP_ENTRIES;
    }

    r->results = static_results;
    r->results_allocated = false;

    for (uint64_t i = 0; i < count; i++) {
        serial_puts("memmap_validate: loop i=");
        num_print_dec64(i);
        serial_putc('\n');
        volatile uint64_t *entry_ptr_addr =
            (volatile uint64_t *)(entries_array_addr + i * 8);
        volatile uint64_t entry_ptr_val = *entry_ptr_addr;
        serial_puts("memmap_validate: entry_ptr_val=");
        put_uint64_hex(entry_ptr_val);
        serial_putc('\n');
        volatile uint64_t *entry_ptr = (volatile uint64_t *)entry_ptr_val;
        const struct limine_memmap_entry *entry =
            (const struct limine_memmap_entry *)entry_ptr;
        serial_puts("memmap_validate: entry=");
        put_uint64_hex((uint64_t)entry);
        serial_putc('\n');
        validate_entry(entry, i, &r->results[i]);
        serial_puts("memmap_validate: validate_entry returned\n");
    }

    return r->overall_code;
}

void memmap_validation_result_free(struct memmap_validation_result *result) {
    (void)result;
}

void memmap_entry_report_serial(const struct memmap_entry_result *entry) {
    (void)entry;
}

void memmap_report_serial(const struct memmap_validation_result *result) {
    (void)result;
}