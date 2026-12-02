/* ORION kernel main — Full Core OS Kernel
 *
 * Initializes and verifies all core x86_64 OS subsystems:
 *   1. Serial console & Framebuffer
 *   2. 64-bit GDT + TSS (IST1 #DF stack) + 256-entry IDT
 *   3. Limine Memory Map + Bitmap PMM
 *   4. 4-Level Paging (CR0.WP, EFER.NXE, W^X)
 *   5. Virtual-Memory Kernel Heap (guard pages, coalescing)
 *   6. 8259 PIC + 100 Hz PIT Hardware Timer IRQ0 + PS/2 Keyboard IRQ1
 *   7. VFS + In-Memory RAMFS (/etc/orion-release, /tmp, traversal protection)
 *   8. Process Management (x86_64 context-switch scheduler)
 *   9. Syscall Interface (int 0x80 gate with strict validation)
 */

#include "orion/types.h"
#include "orion/limine.h"
#include "orion/lib/num.h"
#include "orion/drivers/serial.h"
#include "orion/drivers/fb.h"
#include "orion/drivers/pit.h"
#include "orion/drivers/keyboard.h"
#include "orion/drivers/pci.h"
#include "orion/drivers/ahci.h"
#include "orion/arch/x86_64/gdt.h"
#include "orion/arch/x86_64/idt.h"
#include "orion/arch/x86_64/pic.h"
#include "orion/arch/x86_64/paging.h"
#include "orion/mm/memmap.h"
#include "orion/mm/pmm.h"
#include "orion/mm/heap.h"
#include "orion/fs/vfs.h"
#include "orion/proc/proc.h"
#include "orion/proc/elf.h"
#include "orion/sys/syscall.h"
#include "orion/user_bins.h"

/* Response pointers filled by Limine (defined in boot.asm) */
extern void *fb_response;
extern void *mmap_response;
extern void *rsdp_response;
extern void *fw_response;
extern void *hhdm_response;

/* ---- Self-test: GDT + TSS + IDT ---- */
static bool test_gdt_idt(void) {
    gdt_init();
    idt_init();
    if (!gdt_is_ready() || !idt_is_ready()) {
        serial_puts("GDT_IDT: FAIL\n");
        return false;
    }
    serial_puts("GDT_IDT: PASS\n");
    return true;
}

/* ---- Self-test: PMM ---- */
static bool test_pmm(const struct memmap_validation_result *mmap_result,
                     uint64_t hhdm_offset) {
    if (pmm_init(mmap_result, hhdm_offset) != 0) {
        serial_puts("PMM: FAIL (pmm_init)\n");
        return false;
    }

    struct pmm_stats before;
    pmm_get_stats(&before);
    serial_puts("pmm: total_pages=");
    num_print_dec64(before.total_pages);
    serial_puts(" free_pages=");
    num_print_dec64(before.free_pages);
    serial_putc('\n');

    uint64_t p1 = pmm_alloc_page();
    uint64_t p2 = pmm_alloc_page();
    if (p1 == 0 || p2 == 0 || p1 == p2 ||
        (p1 & (PAGE_SIZE - 1)) != 0 || (p2 & (PAGE_SIZE - 1)) != 0) {
        serial_puts("PMM: FAIL (alloc)\n");
        return false;
    }

    volatile uint64_t *v1 = (volatile uint64_t *)pmm_phys_to_virt(p1);
    if (v1[0] != 0 || v1[511] != 0) {
        serial_puts("PMM: FAIL (not zeroed)\n");
        return false;
    }
    v1[0] = 0xCAFEBABE12345678ULL;
    if (v1[0] != 0xCAFEBABE12345678ULL) {
        serial_puts("PMM: FAIL (rw mismatch)\n");
        return false;
    }

    if (pmm_free_page(p1) != 0 || pmm_free_page(p2) != 0) {
        serial_puts("PMM: FAIL (free)\n");
        return false;
    }
    if (pmm_free_page(p1) == 0) {
        serial_puts("PMM: FAIL (double-free allowed)\n");
        return false;
    }

    struct pmm_stats after;
    pmm_get_stats(&after);
    if (after.free_pages != before.free_pages) {
        serial_puts("PMM: FAIL (page leak)\n");
        return false;
    }

    serial_puts("PMM: PASS\n");
    return true;
}

/* ---- Self-test: 4-Level Paging (VMM) ---- */
static bool test_paging(void) {
    if (vmm_init() != VMM_OK) {
        serial_puts("PAGING: FAIL (vmm_init)\n");
        return false;
    }
    if (!vmm_is_wp_enabled() || !vmm_is_nxe_enabled()) {
        serial_puts("PAGING: FAIL (CR0.WP or EFER.NXE disabled)\n");
        return false;
    }

    uint64_t pml4 = vmm_kernel_pml4();
    uint64_t test_va = 0xFFFFFFFF98000000ULL;
    uint64_t test_pa = pmm_alloc_page();
    if (test_pa == 0) {
        serial_puts("PAGING: FAIL (alloc)\n");
        return false;
    }

    if (vmm_map_page(pml4, test_va, test_pa, VMM_FLAG_WRITE | VMM_FLAG_EXEC) != VMM_ERR_WX_VIOLATION) {
        serial_puts("PAGING: FAIL (W^X not enforced)\n");
        pmm_free_page(test_pa);
        return false;
    }
    if (vmm_map_page(pml4, test_va, test_pa, VMM_FLAG_WRITE) != VMM_OK) {
        serial_puts("PAGING: FAIL (map)\n");
        pmm_free_page(test_pa);
        return false;
    }

    uint64_t resolved = 0, pte = 0;
    if (vmm_virt_to_phys(pml4, test_va, &resolved) != VMM_OK || resolved != test_pa) {
        serial_puts("PAGING: FAIL (translate)\n");
        pmm_free_page(test_pa);
        return false;
    }
    if (vmm_get_pte(pml4, test_va, &pte) != VMM_OK || !(pte & PTE_NX) || !(pte & PTE_WRITABLE)) {
        serial_puts("PAGING: FAIL (PTE flags)\n");
        pmm_free_page(test_pa);
        return false;
    }

    volatile uint64_t *va_ptr = (volatile uint64_t *)test_va;
    volatile uint64_t *pa_ptr = (volatile uint64_t *)pmm_phys_to_virt(test_pa);
    *va_ptr = 0x55AA123456789ABCULL;
    if (*pa_ptr != 0x55AA123456789ABCULL) {
        serial_puts("PAGING: FAIL (VA/PA coherence)\n");
        pmm_free_page(test_pa);
        return false;
    }

    uint64_t unmapped_pa = 0;
    if (vmm_unmap_page(pml4, test_va, &unmapped_pa) != VMM_OK || unmapped_pa != test_pa) {
        serial_puts("PAGING: FAIL (unmap)\n");
        pmm_free_page(test_pa);
        return false;
    }
    if (vmm_virt_to_phys(pml4, test_va, &resolved) != VMM_ERR_NOT_MAPPED) {
        serial_puts("PAGING: FAIL (still mapped)\n");
        pmm_free_page(test_pa);
        return false;
    }

    pmm_free_page(test_pa);
    serial_puts("PAGING: PASS\n");
    return true;
}

/* ---- Self-test: Kernel Heap ---- */
static bool test_heap(void) {
    if (heap_init() != 0) {
        serial_puts("HEAP: FAIL (heap_init)\n");
        return false;
    }

    uint64_t guard_pa = 0;
    if (vmm_virt_to_phys(vmm_kernel_pml4(), KERNEL_HEAP_GUARD_LOW, &guard_pa) != VMM_ERR_NOT_MAPPED) {
        serial_puts("HEAP: FAIL (guard page mapped)\n");
        return false;
    }

    uint8_t *a = (uint8_t *)kmalloc(24);
    uint8_t *b = (uint8_t *)kzalloc(128);
    uint8_t *c = (uint8_t *)kmalloc(4096);
    if (!a || !b || !c || ((((uint64_t)a | (uint64_t)b | (uint64_t)c) & 0xFULL) != 0)) {
        serial_puts("HEAP: FAIL (alloc/align)\n");
        return false;
    }

    for (size_t i = 0; i < 128; i++) {
        if (b[i] != 0) { serial_puts("HEAP: FAIL (kzalloc)\n"); return false; }
    }
    for (size_t i = 0; i < 24; i++) a[i] = 0xA1;
    for (size_t i = 0; i < 128; i++) b[i] = 0xB2;
    for (size_t i = 0; i < 4096; i++) c[i] = 0xC3;

    if (kfree(b) != 0 || kfree(b) == 0) {
        serial_puts("HEAP: FAIL (free/double-free)\n");
        return false;
    }
    void *b2 = kmalloc(64);
    if (!b2 || kfree(a) != 0 || kfree(b2) != 0 || kfree(c) != 0) {
        serial_puts("HEAP: FAIL (realloc/free)\n");
        return false;
    }

    struct heap_stats hs;
    heap_get_stats(&hs);
    if (hs.active_allocs != 0 || hs.used_bytes != 0) {
        serial_puts("HEAP: FAIL (leak)\n");
        return false;
    }

    serial_puts("HEAP: PASS\n");
    return true;
}

/* ---- Self-test: PIC + PIT 100Hz Hardware Timer + PS/2 Keyboard ---- */
static bool test_timer_and_keyboard(void) {
    pic_remap(IDT_IRQ_BASE, IDT_IRQ_BASE + 8);
    pit_init(PIT_DEFAULT_HZ);
    kbd_init();

    /* Enable hardware interrupts and wait for at least 5 real PIT IRQ0 ticks */
    __asm__ volatile ("sti");
    while (pit_ticks() < 5) {
        __asm__ volatile ("hlt");
    }

    serial_puts("pit: ticks=");
    num_print_dec64(pit_ticks());
    serial_puts(" uptime_ms=");
    num_print_dec64(pit_uptime_ms());
    serial_putc('\n');
    serial_puts("TIMER_IRQ: PASS\n");

    /* Verify PS/2 keyboard scancode decoder + ring buffer */
    kbd_feed_scancode(0x18); /* 'o' */
    kbd_feed_scancode(0x13); /* 'r' */
    char c1 = 0, c2 = 0;
    if (!kbd_is_ready() || !kbd_getchar_nonblock(&c1) || !kbd_getchar_nonblock(&c2) ||
        c1 != 'o' || c2 != 'r') {
        serial_puts("KEYBOARD: FAIL\n");
        return false;
    }
    serial_puts("KEYBOARD: PASS\n");
    return true;
}

/* ---- Self-test: VFS + In-Memory RAMFS ---- */
static bool test_vfs(void) {
    if (vfs_init() != VFS_OK) {
        serial_puts("VFS_RAMFS: FAIL (init)\n");
        return false;
    }

    struct vfs_stat st;
    if (vfs_stat("/etc/orion-release", &st) != VFS_OK || st.type != VFS_TYPE_FILE || st.size == 0) {
        serial_puts("VFS_RAMFS: FAIL (stat)\n");
        return false;
    }

    /* Security check: path traversal must be rejected */
    if (vfs_open("/../etc/orion-release", VFS_O_RDONLY) != VFS_ERR_TRAVERSAL) {
        serial_puts("VFS_RAMFS: FAIL (traversal allowed)\n");
        return false;
    }

    int fd = vfs_open("/tmp/test.txt", VFS_O_RDWR | VFS_O_CREAT | VFS_O_TRUNC);
    if (fd < 0) {
        serial_puts("VFS_RAMFS: FAIL (create)\n");
        return false;
    }
    const char *msg = "ORION_VFS_OK";
    if (vfs_write(fd, msg, 12) != 12) {
        serial_puts("VFS_RAMFS: FAIL (write)\n");
        return false;
    }
    vfs_close(fd);

    fd = vfs_open("/tmp/test.txt", VFS_O_RDONLY);
    char buf[16];
    for (int i = 0; i < 16; i++) buf[i] = 0;
    if (fd < 0 || vfs_read(fd, buf, 12) != 12) {
        serial_puts("VFS_RAMFS: FAIL (read)\n");
        return false;
    }
    vfs_close(fd);

    for (int i = 0; i < 12; i++) {
        if (buf[i] != msg[i]) {
            serial_puts("VFS_RAMFS: FAIL (verify)\n");
            return false;
        }
    }

    if (vfs_unlink("/tmp/test.txt") != VFS_OK) {
        serial_puts("VFS_RAMFS: FAIL (unlink)\n");
        return false;
    }

    serial_puts("VFS_RAMFS: PASS\n");
    return true;
}

/* ---- Self-test: Process Management + Real int 0x80 Syscalls ---- */
static uint32_t proc_trace[16];
static uint32_t proc_trace_len = 0;
static bool proc_stack_ok = true;
static bool proc_syscall_ok = true;

static void worker_task(void *arg) {
    uint32_t id = (uint32_t)(uint64_t)arg;
    struct orion_task *self = proc_current();

    /* Invoke real int 0x80 SYS_GETPID from inside worker task */
    int64_t pid = orion_syscall3(SYS_GETPID, 0, 0, 0);
    if (pid != (int64_t)self->pid) {
        proc_syscall_ok = false;
    }

    for (uint32_t step = 0; step < 3; step++) {
        volatile uint64_t stack_probe = 0;
        uint64_t sp_addr = (uint64_t)&stack_probe;
        uint64_t base = (uint64_t)self->stack_base;
        if (sp_addr < base || sp_addr >= base + self->stack_size) {
            proc_stack_ok = false;
        }

        if (proc_trace_len < 16) {
            proc_trace[proc_trace_len++] = (id << 8) | step;
        }
        /* Yield via real int 0x80 SYS_YIELD */
        orion_syscall3(SYS_YIELD, 0, 0, 0);
    }
}

static bool test_proc_and_syscalls(void) {
    if (proc_init() != 0) {
        serial_puts("PROC: FAIL (proc_init)\n");
        return false;
    }
    syscall_init();

    /* Direct int 0x80 syscall verification */
    const char *hello = "syscall: int 0x80 write ok\n";
    int64_t wr = orion_syscall3(SYS_WRITE, 1, (uint64_t)hello, 27);
    int64_t up = orion_syscall3(SYS_UPTIME_MS, 0, 0, 0);
    struct vfs_stat st;
    int64_t st_rc = orion_syscall3(SYS_FS_STAT, (uint64_t)"/etc/orion-release", (uint64_t)&st, 0);
    int64_t bad = orion_syscall3(999, 0, 0, 0);
    int64_t bad_fd = orion_syscall3(SYS_WRITE, 99, (uint64_t)hello, 5);

    if (wr != 27 || up <= 0 || st_rc != 0 || bad != SYSCALL_ERR_NOSYS || bad_fd != SYSCALL_ERR_INVAL) {
        serial_puts("SYSCALL: FAIL\n");
        return false;
    }

    proc_trace_len = 0;
    proc_stack_ok = true;
    proc_syscall_ok = true;

    struct heap_stats hs_before;
    heap_get_stats(&hs_before);

    uint64_t pid_a = proc_spawn("worker_a", worker_task, (void *)1ULL);
    uint64_t pid_b = proc_spawn("worker_b", worker_task, (void *)2ULL);
    if (pid_a == 0 || pid_b == 0 || pid_a == pid_b) {
        serial_puts("PROC: FAIL (spawn)\n");
        return false;
    }

    proc_schedule_all();

    if (!proc_syscall_ok) {
        serial_puts("SYSCALL: FAIL (task getpid)\n");
        return false;
    }
    serial_puts("SYSCALL: PASS\n");

    if (!proc_stack_ok || proc_trace_len != 6) {
        serial_puts("PROC: FAIL (stack/trace)\n");
        return false;
    }

    const uint32_t expected[6] = {
        (1U << 8) | 0U, (2U << 8) | 0U,
        (1U << 8) | 1U, (2U << 8) | 1U,
        (1U << 8) | 2U, (2U << 8) | 2U
    };
    for (uint32_t i = 0; i < 6; i++) {
        if (proc_trace[i] != expected[i]) {
            serial_puts("PROC: FAIL (interleave order)\n");
            return false;
        }
    }

    struct heap_stats hs_after;
    heap_get_stats(&hs_after);
    if (hs_after.active_allocs != hs_before.active_allocs) {
        serial_puts("PROC: FAIL (stack leak)\n");
        return false;
    }

    struct proc_stats ps;
    proc_get_stats(&ps);
    serial_puts("proc: switches=");
    num_print_dec64(ps.total_switches);
    serial_puts(" terminated=");
    num_print_dec64(ps.terminated_tasks);
    serial_putc('\n');
    serial_puts("PROC: PASS\n");
    return true;
}

/* ---- Self-test: Phase 4 Ring 3 ELF64 + Per-Process PML4 + Fault Isolation ---- */
static bool test_ring3_elf(void) {
    /* Re-init proc table so /bin/init spawns cleanly as PID 1 */
    if (proc_init() != 0) {
        serial_puts("RING3: FAIL (proc_init)\n");
        return false;
    }

    /* Embed freestanding user/init.elf into RAMFS at /bin/init */
    vfs_mkdir("/bin");
    int fd = vfs_open("/bin/init", VFS_O_RDWR | VFS_O_CREAT | VFS_O_TRUNC);
    if (fd < 0) {
        serial_puts("RING3: FAIL (create /bin/init)\n");
        return false;
    }
    if (vfs_write(fd, user_init_elf, user_init_elf_len) != (int64_t)user_init_elf_len) {
        vfs_close(fd);
        serial_puts("RING3: FAIL (write /bin/init)\n");
        return false;
    }
    vfs_close(fd);

    /* Read /bin/init back from RAMFS */
    struct vfs_stat st;
    if (vfs_stat("/bin/init", &st) != VFS_OK || st.size != user_init_elf_len) {
        serial_puts("RING3: FAIL (stat /bin/init)\n");
        return false;
    }
    uint8_t *elf_buf = (uint8_t *)kmalloc((size_t)st.size);
    if (!elf_buf) {
        serial_puts("RING3: FAIL (kmalloc)\n");
        return false;
    }
    fd = vfs_open("/bin/init", VFS_O_RDONLY);
    if (fd < 0 || vfs_read(fd, elf_buf, (size_t)st.size) != (int64_t)st.size) {
        if (fd >= 0) vfs_close(fd);
        kfree(elf_buf);
        serial_puts("RING3: FAIL (read /bin/init)\n");
        return false;
    }
    vfs_close(fd);

    struct pmm_stats pmm_before;
    pmm_get_stats(&pmm_before);

    /* Pre-feed 'K' + "uname\nexit\n" into PS/2 keyboard ring buffer */
    kbd_feed_scancode(0x2A); kbd_feed_scancode(0x25); kbd_feed_scancode(0xAA); /* 'K' */
    /* "uname\n" = u(0x16) n(0x31) a(0x1E) m(0x32) e(0x12) \n(0x1C) */
    kbd_feed_scancode(0x16); kbd_feed_scancode(0x31); kbd_feed_scancode(0x1E);
    kbd_feed_scancode(0x32); kbd_feed_scancode(0x12); kbd_feed_scancode(0x1C);
    /* "exit\n" = e(0x12) x(0x2D) i(0x17) t(0x14) \n(0x1C) */
    kbd_feed_scancode(0x12); kbd_feed_scancode(0x2D); kbd_feed_scancode(0x17);
    kbd_feed_scancode(0x14); kbd_feed_scancode(0x1C);

    /* 1. Load and spawn /bin/init as PID 1 in isolated Ring 3 PML4 */
    struct elf_load_result init_img;
    if (elf64_load_user(elf_buf, (size_t)st.size, &init_img) != ELF_OK) {
        kfree(elf_buf);
        serial_puts("RING3: FAIL (elf64_load_user init)\n");
        return false;
    }
    kfree(elf_buf);

    uint64_t init_pid = proc_spawn_user("/bin/init", init_img.pml4_phys,
                                        init_img.entry_rip, init_img.user_rsp);
    if (init_pid != 1) {
        vmm_destroy_user_pml4(init_img.pml4_phys);
        serial_puts("RING3: FAIL (PID != 1)\n");
        return false;
    }

    proc_schedule_all();

    /* 2. Load and spawn adversarial Ring 3 fault_test (dereferences kernel address) */
    struct elf_load_result fault_img;
    if (elf64_load_user(user_fault_test_elf, user_fault_test_elf_len, &fault_img) != ELF_OK) {
        serial_puts("RING3: FAIL (elf64_load_user fault_test)\n");
        return false;
    }
    uint64_t fault_pid = proc_spawn_user("fault_test", fault_img.pml4_phys,
                                         fault_img.entry_rip, fault_img.user_rsp);
    if (fault_pid == 0) {
        vmm_destroy_user_pml4(fault_img.pml4_phys);
        serial_puts("RING3: FAIL (spawn fault_test)\n");
        return false;
    }

    proc_schedule_all();

    /* Verify fault_test was killed by Ring 3 #PF while kernel stayed alive */
    struct proc_stats ps;
    proc_get_stats(&ps);
    if (ps.user_faults_killed != 1) {
        serial_puts("USER_FAULT_ISOLATED: FAIL\n");
        return false;
    }

    /* Verify zero physical frame leaks after reaping both user PML4s */
    struct pmm_stats pmm_after;
    pmm_get_stats(&pmm_after);
    if (pmm_after.free_pages != pmm_before.free_pages) {
        serial_puts("RING3: FAIL (PML4 page leak)\n");
        return false;
    }

    serial_puts("USER_FAULT_ISOLATED: PASS\n");
    serial_puts("ORION_PHASE4_RING3_ELF_OK\n");
    return true;
}

/* ---- Self-test: Phase 5 PCI / PCIe Bus Enumeration ---- */
static bool test_pci(void) {
    size_t count = pci_init();
    pci_dump_serial();

    if (count < 3) {
        serial_puts("PCI_ENUM: FAIL (too few devices)\n");
        return false;
    }

    const struct pci_device *host = pci_find_class(PCI_CLASS_BRIDGE, PCI_SUBCLASS_HOST, -1);
    const struct pci_device *ahci = pci_find_class(PCI_CLASS_STORAGE, PCI_SUBCLASS_SATA, PCI_PROGIF_AHCI);
    if (!host || !ahci || ahci->bar[5] == 0 || ahci->bar_is_io[5]) {
        serial_puts("PCI_ENUM: FAIL (missing Host Bridge or AHCI MMIO BAR5)\n");
        return false;
    }

    serial_puts("pci: enumerated=");
    num_print_dec64((uint64_t)count);
    serial_puts(" ahci_abar=");
    num_print_hex64(ahci->bar[5]);
    serial_putc('\n');
    serial_puts("PCI_ENUM: PASS\n");
    serial_puts("ORION_PHASE5_PCI_OK\n");

    /* Phase 5B: AHCI SATA Block Storage DMA Read/Write (when disk attached) */
    int ahci_rc = ahci_init();
    if (ahci_rc == 0) {
        uint8_t sector[AHCI_SECTOR_SIZE];
        if (ahci_read_sectors(0, 1, sector) != 0) {
            serial_puts("AHCI_BLK: FAIL (read LBA 0)\n");
            return false;
        }
        const char *magic = "ORION_AHCI_DISK_OK";
        bool magic_ok = true;
        for (int i = 0; i < 18; i++) {
            if ((char)sector[i] != magic[i]) {
                magic_ok = false;
                break;
            }
        }
        /* Write + read-back verification on LBA 1 */
        uint8_t wbuf[AHCI_SECTOR_SIZE], rbuf[AHCI_SECTOR_SIZE];
        for (uint32_t i = 0; i < AHCI_SECTOR_SIZE; i++) {
            wbuf[i] = (uint8_t)((i * 7U) ^ 0x5AU);
            rbuf[i] = 0;
        }
        if (ahci_write_sectors(1, 1, wbuf) != 0 || ahci_read_sectors(1, 1, rbuf) != 0) {
            serial_puts("AHCI_BLK: FAIL (rw LBA 1)\n");
            return false;
        }
        bool rw_ok = true;
        for (uint32_t i = 0; i < AHCI_SECTOR_SIZE; i++) {
            if (rbuf[i] != wbuf[i]) { rw_ok = false; break; }
        }
        if (!magic_ok || !rw_ok) {
            serial_puts("AHCI_BLK: FAIL (verify)\n");
            return false;
        }
        serial_puts("AHCI_BLK: PASS\n");
    } else {
        serial_puts("ahci: no SATA disk attached (skipped DMA r/w)\n");
    }
    return true;
}

void kmain(void) {
    serial_init();
    serial_puts("ORION kernel loaded\n");

    struct limine_framebuffer_response *fb_resp =
        (struct limine_framebuffer_response *)fb_response;
    fb_init(fb_resp);

    if (fb.available) {
        serial_puts("Framebuffer available\n");
        fb_clear(0x00101010);
    } else {
        serial_puts("No framebuffer reported by Limine\n");
    }

    struct limine_memmap_response *mmap_resp =
        (struct limine_memmap_response *)mmap_response;
    struct limine_hhdm_response *hhdm_resp =
        (struct limine_hhdm_response *)hhdm_response;

    if (!mmap_resp || !hhdm_resp || hhdm_resp->offset == 0) {
        serial_puts("ERROR: Missing Limine memmap or HHDM response\n");
    } else {
        struct memmap_validation_result mmap_result;
        int rc = memmap_validate(mmap_resp, &mmap_result);
        serial_puts("memmap: validation returned code=");
        num_print_dec64((uint64_t)(rc < 0 ? -rc : rc));
        serial_putc('\n');
        memmap_report_serial(&mmap_result);

        bool ok = true;
        ok = ok && test_gdt_idt();
        ok = ok && test_pmm(&mmap_result, hhdm_resp->offset);
        ok = ok && test_paging();
        ok = ok && test_heap();
        ok = ok && test_timer_and_keyboard();
        ok = ok && test_vfs();
        ok = ok && test_proc_and_syscalls();
        ok = ok && test_ring3_elf();
        ok = ok && test_pci();

        if (ok) {
            serial_puts("ORION_PHASE2_MM_PROC_OK\n");
            serial_puts("ORION_FULL_OS_CORE_OK\n");
        } else {
            serial_puts("ORION_FULL_OS_CORE_FAIL\n");
        }

        memmap_validation_result_free(&mmap_result);
    }

    __asm__ volatile ("cli\nhlt" : : : "memory");
    for (;;) {
        __asm__ volatile ("hlt");
    }
}
