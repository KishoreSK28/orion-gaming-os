/* ORION AHCI (SATA) Block Storage Driver implementation */

#include "orion/drivers/ahci.h"
#include "orion/drivers/pci.h"
#include "orion/arch/x86_64/paging.h"
#include "orion/mm/pmm.h"

#define AHCI_MMIO_VA        0xFFFFFFFF9A000000ULL
#define SATA_SIG_ATA        0x00000101U

#define HBA_PORT_IPM_ACTIVE 1U
#define HBA_PORT_DET_PRES   3U

#define HBA_PxCMD_ST        (1U << 0)
#define HBA_PxCMD_FRE       (1U << 4)
#define HBA_PxCMD_FR        (1U << 14)
#define HBA_PxCMD_CR        (1U << 15)

#define ATA_DEV_BUSY        0x80U
#define ATA_DEV_DRQ         0x08U
#define ATA_CMD_READ_DMA_EX  0x25U
#define ATA_CMD_WRITE_DMA_EX 0x35U
#define FIS_TYPE_REG_H2D    0x27U

struct hba_port {
    volatile uint32_t clb;
    volatile uint32_t clbu;
    volatile uint32_t fb;
    volatile uint32_t fbu;
    volatile uint32_t is;
    volatile uint32_t ie;
    volatile uint32_t cmd;
    volatile uint32_t rsv0;
    volatile uint32_t tfd;
    volatile uint32_t sig;
    volatile uint32_t ssts;
    volatile uint32_t sctl;
    volatile uint32_t serr;
    volatile uint32_t sact;
    volatile uint32_t ci;
    volatile uint32_t sntf;
    volatile uint32_t fbs;
    volatile uint32_t rsv1[11];
    volatile uint32_t vendor[4];
};

struct hba_mem {
    volatile uint32_t cap;
    volatile uint32_t ghc;
    volatile uint32_t is;
    volatile uint32_t pi;
    volatile uint32_t vs;
    volatile uint32_t ccc_ctl;
    volatile uint32_t ccc_pts;
    volatile uint32_t em_loc;
    volatile uint32_t em_ctl;
    volatile uint32_t cap2;
    volatile uint32_t bohc;
    volatile uint8_t  rsv[0xA0 - 0x2C];
    volatile uint8_t  vendor[0x100 - 0xA0];
    struct hba_port   ports[32];
};

struct __attribute__((packed)) hba_cmd_header {
    uint8_t  cfl_a_w_p;  /* bits 0..4: CFL, bit 6: Write */
    uint8_t  r_b_c_pmp;
    uint16_t prdtl;
    volatile uint32_t prdbc;
    uint32_t ctba;
    uint32_t ctbau;
    uint32_t rsv1[4];
};

struct __attribute__((packed)) hba_prdt_entry {
    uint32_t dba;
    uint32_t dbau;
    uint32_t rsv0;
    uint32_t dbc; /* bit 31: I, bits 0..21: byte count - 1 */
};

struct __attribute__((packed)) hba_cmd_tbl {
    uint8_t  cfis[64];
    uint8_t  acmd[16];
    uint8_t  rsv[48];
    struct hba_prdt_entry prdt_entry[1];
};

struct __attribute__((packed)) fis_reg_h2d {
    uint8_t  fis_type;
    uint8_t  pmport_c; /* bit 7: 1 = Command */
    uint8_t  command;
    uint8_t  featurel;
    uint8_t  lba0;
    uint8_t  lba1;
    uint8_t  lba2;
    uint8_t  device;
    uint8_t  lba3;
    uint8_t  lba4;
    uint8_t  lba5;
    uint8_t  featureh;
    uint8_t  countl;
    uint8_t  counth;
    uint8_t  icc;
    uint8_t  control;
    uint8_t  rsv1[4];
};

static struct hba_mem *abar = NULL;
static struct ahci_info info;
static uint64_t clb_phys = 0;
static uint64_t fb_phys  = 0;
static uint64_t ctba_phys = 0;
static uint64_t dma_buf_phys = 0;

static void stop_cmd(struct hba_port *port) {
    port->cmd &= ~HBA_PxCMD_ST;
    port->cmd &= ~HBA_PxCMD_FRE;
    for (int spin = 0; spin < 1000000; spin++) {
        if (!(port->cmd & (HBA_PxCMD_FR | HBA_PxCMD_CR))) {
            break;
        }
    }
}

static void start_cmd(struct hba_port *port) {
    for (int spin = 0; spin < 1000000; spin++) {
        if (!(port->cmd & HBA_PxCMD_CR)) {
            break;
        }
    }
    port->cmd |= HBA_PxCMD_FRE;
    port->cmd |= HBA_PxCMD_ST;
}

int ahci_init(void) {
    info.present = false;
    info.abar_phys = 0;
    info.version = 0;
    info.active_port = -1;

    const struct pci_device *dev =
        pci_find_class(PCI_CLASS_STORAGE, PCI_SUBCLASS_SATA, PCI_PROGIF_AHCI);
    if (!dev || dev->bar[5] == 0 || dev->bar_is_io[5]) {
        return -1;
    }

    pci_enable_bus_master_mmio(dev);

    uint64_t abar_pa = dev->bar[5] & ~(PAGE_SIZE - 1ULL);
    uint64_t pml4 = vmm_kernel_pml4();

    /* Map 2 pages (8 KiB) of ABAR uncached MMIO */
    for (uint64_t i = 0; i < 2; i++) {
        if (vmm_map_page(pml4, AHCI_MMIO_VA + i * PAGE_SIZE,
                         abar_pa + i * PAGE_SIZE,
                         VMM_FLAG_WRITE | VMM_FLAG_NOCACHE) != VMM_OK) {
            return -2;
        }
    }

    abar = (struct hba_mem *)(AHCI_MMIO_VA + (dev->bar[5] & (PAGE_SIZE - 1ULL)));
    abar->ghc |= (1U << 31); /* Ensure AHCI mode enabled */

    info.present = true;
    info.abar_phys = dev->bar[5];
    info.version = abar->vs;

    /* Find first SATA ATA drive */
    uint32_t pi = abar->pi;
    int found = -1;
    for (int i = 0; i < 32; i++) {
        if (!(pi & (1U << i))) continue;
        uint32_t ssts = abar->ports[i].ssts;
        uint8_t det = (uint8_t)(ssts & 0x0FU);
        uint8_t ipm = (uint8_t)((ssts >> 8) & 0x0FU);
        if (det == HBA_PORT_DET_PRES && ipm == HBA_PORT_IPM_ACTIVE &&
            abar->ports[i].sig == SATA_SIG_ATA) {
            found = i;
            break;
        }
    }

    if (found < 0) {
        return -3; /* Controller found, no SATA disk attached */
    }

    clb_phys     = pmm_alloc_page();
    fb_phys      = pmm_alloc_page();
    ctba_phys    = pmm_alloc_page();
    dma_buf_phys = pmm_alloc_page();
    if (!clb_phys || !fb_phys || !ctba_phys || !dma_buf_phys) {
        return -4;
    }

    struct hba_port *port = &abar->ports[found];
    stop_cmd(port);

    port->clb  = (uint32_t)(clb_phys & 0xFFFFFFFFULL);
    port->clbu = (uint32_t)(clb_phys >> 32);
    port->fb   = (uint32_t)(fb_phys & 0xFFFFFFFFULL);
    port->fbu  = (uint32_t)(fb_phys >> 32);
    port->is   = 0xFFFFFFFFU;
    port->serr = 0xFFFFFFFFU;

    struct hba_cmd_header *hdr = (struct hba_cmd_header *)pmm_phys_to_virt(clb_phys);
    hdr[0].ctba  = (uint32_t)(ctba_phys & 0xFFFFFFFFULL);
    hdr[0].ctbau = (uint32_t)(ctba_phys >> 32);
    hdr[0].prdtl = 1;

    start_cmd(port);
    info.active_port = found;
    return 0;
}

void ahci_get_info(struct ahci_info *out) {
    if (out) {
        *out = info;
    }
}

static int ahci_rw_dma(uint64_t lba, uint16_t count, void *buf, bool write) {
    if (!abar || info.active_port < 0 || !buf || count == 0 || count > 8) {
        return -1;
    }

    uint32_t bytes = (uint32_t)count * AHCI_SECTOR_SIZE;
    uint8_t *dma_virt = (uint8_t *)pmm_phys_to_virt(dma_buf_phys);
    if (write) {
        const uint8_t *src = (const uint8_t *)buf;
        for (uint32_t i = 0; i < bytes; i++) dma_virt[i] = src[i];
    }

    struct hba_port *port = &abar->ports[info.active_port];
    port->is = 0xFFFFFFFFU;

    /* Wait until port is not busy */
    for (int spin = 0; spin < 1000000; spin++) {
        if (!(port->tfd & (ATA_DEV_BUSY | ATA_DEV_DRQ))) break;
    }
    if (port->tfd & (ATA_DEV_BUSY | ATA_DEV_DRQ)) {
        return -2;
    }

    struct hba_cmd_header *hdr = (struct hba_cmd_header *)pmm_phys_to_virt(clb_phys);
    hdr[0].cfl_a_w_p = (uint8_t)((sizeof(struct fis_reg_h2d) / sizeof(uint32_t))
                                 | (write ? (1U << 6) : 0U));
    hdr[0].r_b_c_pmp = 0;
    hdr[0].prdtl = 1;
    hdr[0].prdbc = 0;

    struct hba_cmd_tbl *tbl = (struct hba_cmd_tbl *)pmm_phys_to_virt(ctba_phys);
    uint8_t *tp = (uint8_t *)tbl;
    for (size_t i = 0; i < sizeof(struct hba_cmd_tbl); i++) tp[i] = 0;

    tbl->prdt_entry[0].dba  = (uint32_t)(dma_buf_phys & 0xFFFFFFFFULL);
    tbl->prdt_entry[0].dbau = (uint32_t)(dma_buf_phys >> 32);
    tbl->prdt_entry[0].dbc  = (bytes - 1U) | (1U << 31);

    struct fis_reg_h2d *fis = (struct fis_reg_h2d *)&tbl->cfis[0];
    fis->fis_type = FIS_TYPE_REG_H2D;
    fis->pmport_c = 1U << 7; /* Command */
    fis->command  = write ? ATA_CMD_WRITE_DMA_EX : ATA_CMD_READ_DMA_EX;
    fis->lba0     = (uint8_t)(lba & 0xFFULL);
    fis->lba1     = (uint8_t)((lba >> 8) & 0xFFULL);
    fis->lba2     = (uint8_t)((lba >> 16) & 0xFFULL);
    fis->device   = 1U << 6; /* LBA mode */
    fis->lba3     = (uint8_t)((lba >> 24) & 0xFFULL);
    fis->lba4     = (uint8_t)((lba >> 32) & 0xFFULL);
    fis->lba5     = (uint8_t)((lba >> 40) & 0xFFULL);
    fis->countl   = (uint8_t)(count & 0xFFU);
    fis->counth   = (uint8_t)((count >> 8) & 0xFFU);

    /* Issue command in slot 0 */
    port->ci = 1U;

    for (int spin = 0; spin < 2000000; spin++) {
        if (!(port->ci & 1U)) break;
        if (port->is & (1U << 30)) { /* Task File Error */
            return -3;
        }
    }
    if ((port->ci & 1U) || (port->is & (1U << 30))) {
        return -4;
    }

    if (!write) {
        uint8_t *dst = (uint8_t *)buf;
        for (uint32_t i = 0; i < bytes; i++) dst[i] = dma_virt[i];
    }
    return 0;
}

int ahci_read_sectors(uint64_t lba, uint16_t count, void *buf) {
    return ahci_rw_dma(lba, count, buf, false);
}

int ahci_write_sectors(uint64_t lba, uint16_t count, const void *buf) {
    return ahci_rw_dma(lba, count, (void *)buf, true);
}
