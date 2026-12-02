/* ORION PCI / PCIe Bus Enumerator implementation */

#include "orion/drivers/pci.h"
#include "orion/drivers/serial.h"
#include "orion/lib/num.h"

#define PCI_CONFIG_ADDR  0x0CF8U
#define PCI_CONFIG_DATA  0x0CFCU

#define PCI_REG_VENDOR_ID    0x00U
#define PCI_REG_COMMAND      0x04U
#define PCI_REG_STATUS       0x06U
#define PCI_REG_REVISION     0x08U
#define PCI_REG_HEADER_TYPE  0x0EU
#define PCI_REG_BAR0         0x10U
#define PCI_REG_CAP_PTR      0x34U
#define PCI_REG_IRQ_LINE     0x3CU

#define PCI_STATUS_CAP_LIST  (1U << 4)
#define PCI_CAP_ID_PCIE      0x10U
#define PCI_CMD_MEM_SPACE    (1U << 1)
#define PCI_CMD_BUS_MASTER   (1U << 2)

static struct pci_device devices[PCI_MAX_DEVICES];
static size_t device_count = 0;

static inline void outl(uint16_t port, uint32_t val) {
    __asm__ volatile ("outl %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint32_t inl(uint16_t port) {
    uint32_t ret;
    __asm__ volatile ("inl %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

static inline uint32_t pci_addr(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
    return (1U << 31)
         | ((uint32_t)bus << 16)
         | ((uint32_t)(slot & 0x1FU) << 11)
         | ((uint32_t)(func & 0x07U) << 8)
         | ((uint32_t)(offset & 0xFCU));
}

uint32_t pci_read32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
    outl(PCI_CONFIG_ADDR, pci_addr(bus, slot, func, offset));
    return inl(PCI_CONFIG_DATA);
}

uint16_t pci_read16(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
    uint32_t val = pci_read32(bus, slot, func, offset);
    return (uint16_t)((val >> ((offset & 2U) * 8U)) & 0xFFFFU);
}

uint8_t pci_read8(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
    uint32_t val = pci_read32(bus, slot, func, offset);
    return (uint8_t)((val >> ((offset & 3U) * 8U)) & 0xFFU);
}

void pci_write32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint32_t val) {
    outl(PCI_CONFIG_ADDR, pci_addr(bus, slot, func, offset));
    outl(PCI_CONFIG_DATA, val);
}

void pci_write16(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint16_t val) {
    uint32_t cur = pci_read32(bus, slot, func, offset);
    uint32_t shift = (offset & 2U) * 8U;
    cur = (cur & ~(0xFFFFU << shift)) | ((uint32_t)val << shift);
    pci_write32(bus, slot, func, offset, cur);
}

static bool detect_pcie_cap(uint8_t bus, uint8_t slot, uint8_t func) {
    uint16_t status = pci_read16(bus, slot, func, PCI_REG_STATUS);
    if (!(status & PCI_STATUS_CAP_LIST)) {
        return false;
    }

    uint8_t cap_ptr = (uint8_t)(pci_read8(bus, slot, func, PCI_REG_CAP_PTR) & 0xFCU);
    /* Guard against malformed capability loops (max 48 caps in 256-byte space) */
    for (int hop = 0; hop < 48 && cap_ptr >= 0x40U; hop++) {
        uint8_t cap_id = pci_read8(bus, slot, func, cap_ptr);
        if (cap_id == PCI_CAP_ID_PCIE) {
            return true;
        }
        uint8_t next = (uint8_t)(pci_read8(bus, slot, func, (uint8_t)(cap_ptr + 1U)) & 0xFCU);
        if (next == cap_ptr) {
            break;
        }
        cap_ptr = next;
    }
    return false;
}

static void decode_bars(struct pci_device *dev) {
    uint8_t hdr = (uint8_t)(dev->header_type & 0x7FU);
    int max_bars = (hdr == 0x00U) ? 6 : (hdr == 0x01U ? 2 : 0);

    for (int i = 0; i < 6; i++) {
        dev->bar[i] = 0;
        dev->bar_is_io[i] = false;
    }

    for (int i = 0; i < max_bars; i++) {
        uint32_t raw = pci_read32(dev->bus, dev->slot, dev->func,
                                  (uint8_t)(PCI_REG_BAR0 + (uint8_t)(i * 4)));
        if (raw == 0) {
            continue;
        }
        if (raw & 1U) {
            /* I/O Port BAR */
            dev->bar_is_io[i] = true;
            dev->bar[i] = (uint64_t)(raw & 0xFFFFFFFCU);
        } else {
            /* Memory-Mapped I/O BAR */
            uint32_t mem_type = (raw >> 1) & 0x3U;
            uint64_t addr = (uint64_t)(raw & 0xFFFFFFF0U);
            if (mem_type == 0x2U && i + 1 < max_bars) {
                /* 64-bit MMIO BAR spans BAR[i] and BAR[i+1] */
                uint32_t hi = pci_read32(dev->bus, dev->slot, dev->func,
                                         (uint8_t)(PCI_REG_BAR0 + (uint8_t)((i + 1) * 4)));
                addr |= ((uint64_t)hi << 32);
                dev->bar[i] = addr;
                i++; /* Skip upper half slot */
            } else {
                dev->bar[i] = addr;
            }
        }
    }
}

static void probe_function(uint8_t bus, uint8_t slot, uint8_t func) {
    uint16_t vendor = pci_read16(bus, slot, func, PCI_REG_VENDOR_ID);
    if (vendor == PCI_VENDOR_INVALID || device_count >= PCI_MAX_DEVICES) {
        return;
    }

    uint32_t id_reg    = pci_read32(bus, slot, func, 0x00U);
    uint32_t class_reg = pci_read32(bus, slot, func, 0x08U);
    uint8_t  hdr       = pci_read8(bus, slot, func, PCI_REG_HEADER_TYPE);
    uint16_t irq_reg   = pci_read16(bus, slot, func, PCI_REG_IRQ_LINE);

    struct pci_device *dev = &devices[device_count++];
    dev->bus         = bus;
    dev->slot        = slot;
    dev->func        = func;
    dev->vendor_id   = (uint16_t)(id_reg & 0xFFFFU);
    dev->device_id   = (uint16_t)((id_reg >> 16) & 0xFFFFU);
    dev->revision_id = (uint8_t)(class_reg & 0xFFU);
    dev->prog_if     = (uint8_t)((class_reg >> 8) & 0xFFU);
    dev->subclass    = (uint8_t)((class_reg >> 16) & 0xFFU);
    dev->class_code  = (uint8_t)((class_reg >> 24) & 0xFFU);
    dev->header_type = hdr;
    dev->irq_line    = (uint8_t)(irq_reg & 0xFFU);
    dev->irq_pin     = (uint8_t)((irq_reg >> 8) & 0xFFU);
    dev->is_pcie     = detect_pcie_cap(bus, slot, func);

    decode_bars(dev);
}

static void scan_bus(uint8_t bus) {
    for (uint8_t slot = 0; slot < 32; slot++) {
        uint16_t vendor = pci_read16(bus, slot, 0, PCI_REG_VENDOR_ID);
        if (vendor == PCI_VENDOR_INVALID) {
            continue;
        }
        probe_function(bus, slot, 0);

        uint8_t hdr = pci_read8(bus, slot, 0, PCI_REG_HEADER_TYPE);
        if (hdr & 0x80U) {
            /* Multi-function device: probe functions 1..7 */
            for (uint8_t func = 1; func < 8; func++) {
                if (pci_read16(bus, slot, func, PCI_REG_VENDOR_ID) != PCI_VENDOR_INVALID) {
                    probe_function(bus, slot, func);
                }
            }
        }
    }
}

size_t pci_init(void) {
    device_count = 0;

    /* Scan bus 0 first; if PCI-to-PCI bridges exist, also scan their secondary buses */
    scan_bus(0);
    for (size_t i = 0; i < device_count; i++) {
        if (devices[i].class_code == PCI_CLASS_BRIDGE &&
            devices[i].subclass == PCI_SUBCLASS_P2P) {
            uint8_t sec_bus = pci_read8(devices[i].bus, devices[i].slot,
                                        devices[i].func, 0x19U);
            if (sec_bus != 0) {
                scan_bus(sec_bus);
            }
        }
    }

    return device_count;
}

size_t pci_device_count(void) {
    return device_count;
}

const struct pci_device *pci_get_device(size_t index) {
    if (index >= device_count) {
        return NULL;
    }
    return &devices[index];
}

const struct pci_device *pci_find_class(uint8_t class_code, uint8_t subclass, int prog_if) {
    for (size_t i = 0; i < device_count; i++) {
        if (devices[i].class_code == class_code &&
            devices[i].subclass == subclass &&
            (prog_if < 0 || devices[i].prog_if == (uint8_t)prog_if)) {
            return &devices[i];
        }
    }
    return NULL;
}

const struct pci_device *pci_find_vendor_device(uint16_t vendor_id, uint16_t device_id) {
    for (size_t i = 0; i < device_count; i++) {
        if (devices[i].vendor_id == vendor_id && devices[i].device_id == device_id) {
            return &devices[i];
        }
    }
    return NULL;
}

void pci_enable_bus_master_mmio(const struct pci_device *dev) {
    if (!dev) return;
    uint16_t cmd = pci_read16(dev->bus, dev->slot, dev->func, PCI_REG_COMMAND);
    cmd |= (PCI_CMD_MEM_SPACE | PCI_CMD_BUS_MASTER);
    pci_write16(dev->bus, dev->slot, dev->func, PCI_REG_COMMAND, cmd);
}

const char *pci_class_name(uint8_t class_code, uint8_t subclass) {
    if (class_code == PCI_CLASS_BRIDGE) {
        if (subclass == PCI_SUBCLASS_HOST) return "Host Bridge";
        if (subclass == PCI_SUBCLASS_ISA)  return "ISA/LPC Bridge";
        if (subclass == PCI_SUBCLASS_P2P)  return "PCI-to-PCI Bridge";
        return "Bridge";
    }
    if (class_code == PCI_CLASS_STORAGE) {
        if (subclass == PCI_SUBCLASS_SATA) return "SATA/AHCI Controller";
        if (subclass == PCI_SUBCLASS_NVME) return "NVMe Controller";
        return "Storage Controller";
    }
    if (class_code == PCI_CLASS_NETWORK) return "Network Controller";
    if (class_code == PCI_CLASS_DISPLAY) return "Display Controller";
    if (class_code == 0x04U)             return "Multimedia/Audio";
    if (class_code == PCI_CLASS_SERIAL) {
        if (subclass == PCI_SUBCLASS_SMBUS) return "SMBus Controller";
        return "USB/Serial Bus";
    }
    return "PCI Device";
}

void pci_dump_serial(void) {
    serial_puts("=== PCI / PCIe Device Enumeration ===\n");
    for (size_t i = 0; i < device_count; i++) {
        const struct pci_device *d = &devices[i];
        serial_puts("  pci ");
        num_print_dec64(d->bus);
        serial_putc(':');
        num_print_dec64(d->slot);
        serial_putc('.');
        num_print_dec64(d->func);
        serial_puts(" id=");
        num_print_hex64(d->vendor_id);
        serial_putc(':');
        num_print_hex64(d->device_id);
        serial_puts(" class=");
        num_print_hex64(d->class_code);
        serial_putc(':');
        num_print_hex64(d->subclass);
        if (d->is_pcie) {
            serial_puts(" [PCIe]");
        }
        serial_puts(" (");
        serial_puts(pci_class_name(d->class_code, d->subclass));
        serial_puts(")");
        for (int b = 0; b < 6; b++) {
            if (d->bar[b] != 0) {
                serial_puts(" BAR");
                num_print_dec64((uint64_t)b);
                serial_putc('=');
                num_print_hex64(d->bar[b]);
                break;
            }
        }
        serial_putc('\n');
    }
}
