/* ORION AHCI (SATA) Block Storage Driver
 *
 * Discovers the AHCI HBA via PCI (class 0x01, subclass 0x06, prog_if 0x01),
 * maps ABAR as uncached MMIO, probes active SATA ports, and executes real
 * 48-bit LBA DMA sector reads and writes (ATA READ/WRITE DMA EXT).
 */

#ifndef ORION_DRIVERS_AHCI_H
#define ORION_DRIVERS_AHCI_H

#include "orion/types.h"

#define AHCI_SECTOR_SIZE  512U

struct ahci_info {
    bool     present;
    uint64_t abar_phys;
    uint32_t version;
    int      active_port;
};

/* Initialize AHCI controller and first detected SATA disk port.
 * Returns 0 if a SATA disk is ready, negative otherwise.
 */
int ahci_init(void);

/* Query AHCI controller/port status. */
void ahci_get_info(struct ahci_info *out);

/* Read `count` 512-byte sectors starting at `lba` into `buf` (count: 1..8). */
int ahci_read_sectors(uint64_t lba, uint16_t count, void *buf);

/* Write `count` 512-byte sectors starting at `lba` from `buf` (count: 1..8). */
int ahci_write_sectors(uint64_t lba, uint16_t count, const void *buf);

#endif /* ORION_DRIVERS_AHCI_H */
