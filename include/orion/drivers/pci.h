/* ORION PCI / PCIe Bus Enumerator & Configuration Space Driver
 *
 * Scans PCI/PCIe buses via Configuration Mechanism #1 (0xCF8 / 0xCFC),
 * decodes 32-bit/64-bit MMIO and I/O BARs, walks the PCI capability list
 * to detect PCIe devices (Cap ID 0x10), and provides lookup/enable APIs
 * for storage (AHCI/NVMe/VirtIO), network, GPU, and audio drivers.
 */

#ifndef ORION_DRIVERS_PCI_H
#define ORION_DRIVERS_PCI_H

#include "orion/types.h"

#define PCI_MAX_DEVICES     64
#define PCI_VENDOR_INVALID  0xFFFFU

/* Common PCI Class / Subclass codes */
#define PCI_CLASS_STORAGE   0x01U
#define PCI_SUBCLASS_SATA   0x06U
#define PCI_PROGIF_AHCI     0x01U
#define PCI_SUBCLASS_NVME   0x08U
#define PCI_CLASS_NETWORK   0x02U
#define PCI_CLASS_DISPLAY   0x03U
#define PCI_CLASS_BRIDGE    0x06U
#define PCI_SUBCLASS_HOST   0x00U
#define PCI_SUBCLASS_ISA    0x01U
#define PCI_SUBCLASS_P2P    0x04U
#define PCI_CLASS_SERIAL    0x0CU
#define PCI_SUBCLASS_SMBUS  0x05U

struct pci_device {
    uint8_t  bus;
    uint8_t  slot;
    uint8_t  func;
    uint16_t vendor_id;
    uint16_t device_id;
    uint8_t  class_code;
    uint8_t  subclass;
    uint8_t  prog_if;
    uint8_t  revision_id;
    uint8_t  header_type;
    uint8_t  irq_line;
    uint8_t  irq_pin;
    bool     is_pcie;
    uint64_t bar[6];
    bool     bar_is_io[6];
};

/* Raw PCI Configuration Space accessors (Mechanism #1: 0xCF8 / 0xCFC) */
uint32_t pci_read32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset);
uint16_t pci_read16(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset);
uint8_t  pci_read8(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset);
void     pci_write32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint32_t val);
void     pci_write16(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint16_t val);

/* Enumerate all PCI/PCIe buses and populate the internal device table.
 * Returns number of discovered devices.
 */
size_t pci_init(void);

size_t pci_device_count(void);
const struct pci_device *pci_get_device(size_t index);

/* Lookup helpers (pass prog_if = -1 to match any prog_if). */
const struct pci_device *pci_find_class(uint8_t class_code, uint8_t subclass, int prog_if);
const struct pci_device *pci_find_vendor_device(uint16_t vendor_id, uint16_t device_id);

/* Enable MMIO decoding + Bus Mastering in PCI Command register. */
void pci_enable_bus_master_mmio(const struct pci_device *dev);

/* Human-readable class/subclass label and serial report dump. */
const char *pci_class_name(uint8_t class_code, uint8_t subclass);
void pci_dump_serial(void);

#endif /* ORION_DRIVERS_PCI_H */
