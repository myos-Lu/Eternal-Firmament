#include "efk.h"
#include "paging.h"
#include "ahci.h"

extern uintptr_t pmm_alloc_page(void);

extern void serial_write(const char *s);
extern void serial_print_hex(uint64_t val);

#define GHC_AE 0x80000000u

static volatile uint8_t *abar;
static int port_count;
static int port_map[32];

static inline uint32_t io_inl(uint16_t port) {
    uint32_t v;
    __asm__ volatile ("inl %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}
static inline void io_outl(uint16_t port, uint32_t v) {
    __asm__ volatile ("outl %0, %1" : : "a"(v), "Nd"(port));
}

static uint32_t pci_read(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg) {
    io_outl(0xCF8, 0x80000000u | ((uint32_t)bus << 16) | ((uint32_t)dev << 11) |
                   ((uint32_t)fn << 8) | (reg & 0xFC));
    return io_inl(0xCFC);
}
static void pci_write(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg, uint32_t v) {
    io_outl(0xCF8, 0x80000000u | ((uint32_t)bus << 16) | ((uint32_t)dev << 11) |
                   ((uint32_t)fn << 8) | (reg & 0xFC));
    io_outl(0xCFC, v);
}

static uint32_t reg_rd(uint32_t off) { return *(volatile uint32_t *)(abar + off); }
static void reg_wr(uint32_t off, uint32_t v) { *(volatile uint32_t *)(abar + off) = v; }

static void delay(uint32_t loops) {
    for (volatile uint32_t i = 0; i < loops; i++) { }
}

int ahci_init(void) {
    uint8_t bus = 0, dev = 0, fn = 0;
    uint32_t bar5 = 0;
    int found = 0;

    for (uint32_t b = 0; b < 256 && !found; b++) {
        for (uint32_t d = 0; d < 32 && !found; d++) {
            for (uint32_t f = 0; f < 8 && !found; f++) {
                uint32_t id = pci_read(b, d, f, 0);
                if (id == 0xFFFFFFFFu) continue;
                uint32_t cls = pci_read(b, d, f, 0x08);
                if ((cls & 0xFFFFFF00u) == 0x01060100u) {
                    bus = b; dev = d; fn = f;
                    bar5 = pci_read(b, d, f, 0x24);
                    found = 1;
                }
            }
        }
    }
    if (!found) {
        serial_write("AHCI: no controller\r\n");
        return -1;
    }

    abar = (volatile uint8_t *)(uintptr_t)(bar5 & 0xFFFFFC00u);
    for (uint32_t off = 0; off < 0x2000; off += 4096)
        mmu_map_page((uint64_t)(uintptr_t)abar + off, (uint64_t)(uintptr_t)abar + off, 0x02);

    pci_write(bus, dev, fn, 0x04, pci_read(bus, dev, fn, 0x04) | 0x0007);

    uint32_t cap = reg_rd(0x00);
    uint32_t pi = reg_rd(0x0C);

    reg_wr(0x04, reg_rd(0x04) | GHC_AE);
    delay(1000);

    port_count = 0;
    serial_write("AHCI: controller cap ");
    serial_print_hex(cap);
    serial_write(" pi ");
    serial_print_hex(pi);
    serial_write("\r\n");

    for (int p = 0; p < 32; p++) {
        if (!(pi & (1u << p))) continue;
        uint32_t base = 0x100 + 0x80 * (uint32_t)p;
        uint32_t ssts = reg_rd(base + 0x28);
        uint32_t sig = reg_rd(base + 0x24);
        serial_write("AHCI: port ");
        serial_print_hex((uint64_t)p);
        serial_write(" ssts ");
        serial_print_hex(ssts);
        serial_write(" sig ");
        serial_print_hex(sig);
        serial_write("\r\n");
        if ((ssts & 0xF) != 3) continue;
        if (sig != 0x101) continue;
        port_map[port_count++] = p;
    }

    serial_write("AHCI: ports ");
    serial_print_hex((uint64_t)port_count);
    serial_write("\r\n");
    return port_count > 0 ? 0 : -1;
}

static uint8_t *ahci_clb;
static uint8_t *ahci_fis;
static uint8_t *ahci_ctab;
static uint8_t *ahci_data;
static uint8_t *port_clb[32];
static uint8_t *port_fis[32];
static uint8_t *port_ctab[32];
static uint8_t *port_data[32];

static int ahci_setup_port(int p) {
    uint32_t base = 0x100 + 0x80 * (uint32_t)p;

    if (port_clb[p]) {
        ahci_clb = port_clb[p]; ahci_fis = port_fis[p];
        ahci_ctab = port_ctab[p]; ahci_data = port_data[p];
        return 0;
    }
    ahci_clb = (uint8_t *)(uintptr_t)pmm_alloc_page();
    ahci_fis = (uint8_t *)(uintptr_t)pmm_alloc_page();
    ahci_ctab = (uint8_t *)(uintptr_t)pmm_alloc_page();
    ahci_data = (uint8_t *)(uintptr_t)pmm_alloc_page();
    port_clb[p] = ahci_clb; port_fis[p] = ahci_fis;
    port_ctab[p] = ahci_ctab; port_data[p] = ahci_data;

    reg_wr(base + 0x18, 0);
    for (int i = 0; i < 2000 && (reg_rd(base + 0x18) & 0x8000u); i++) delay(10);
    reg_wr(base + 0x08, (uint32_t)(uintptr_t)ahci_fis);
    reg_wr(base + 0x0C, 0);
    reg_wr(base + 0x00, (uint32_t)(uintptr_t)ahci_clb);
    reg_wr(base + 0x04, 0);
    reg_wr(base + 0x38, 0);
    reg_wr(base + 0x10, 0xFFFFFFFFu);
    reg_wr(base + 0x18, 0x11);
    for (int i = 0; i < 2000 && !(reg_rd(base + 0x18) & 0x01u); i++) delay(10);
    for (int i = 0; i < 2000 && !(reg_rd(base + 0x18) & 0x10u); i++) delay(10);
    return ((reg_rd(base + 0x18) & 0x11u) == 0x11u) ? 0 : -1;
}

int ahci_last_err;

static uint64_t st_reads, st_writes, st_rbytes, st_wbytes;

void ahci_stats(uint64_t *reads, uint64_t *writes, uint64_t *rbytes, uint64_t *wbytes) {
    if (reads) *reads = st_reads;
    if (writes) *writes = st_writes;
    if (rbytes) *rbytes = st_rbytes;
    if (wbytes) *wbytes = st_wbytes;
}

static int ahci_rw(int p, uint32_t lba, uint32_t count, uint8_t *out, int write) {
    uint32_t base = 0x100 + 0x80 * (uint32_t)p;
    if (count == 0 || count > 8) return -4;
    if (ahci_setup_port(p) != 0) { ahci_last_err = 1; return -1; }

    for (int i = 0; i < 4096; i++) ahci_clb[i] = 0;
    for (int i = 0; i < 256; i++) ahci_fis[i] = 0;
    for (int i = 0; i < 4096; i++) ahci_ctab[i] = 0;

    uint8_t *cfis = ahci_ctab;
    cfis[0] = 0x27;
    cfis[1] = 0x80;
    cfis[2] = write ? 0x35 : 0x25;
    cfis[3] = 0;
    cfis[4] = (uint8_t)(lba & 0xFF);
    cfis[5] = (uint8_t)((lba >> 8) & 0xFF);
    cfis[6] = (uint8_t)((lba >> 16) & 0xFF);
    cfis[7] = 0x40;
    cfis[8] = 0;
    cfis[9] = 0;
    cfis[10] = 0;
    cfis[11] = 0;
    cfis[12] = (uint8_t)(count & 0xFF);
    cfis[13] = (uint8_t)((count >> 8) & 0xFF);
    cfis[14] = 0;
    cfis[15] = 0;

    uint32_t *prdt = (uint32_t *)(ahci_ctab + 128);
    prdt[0] = (uint32_t)(uintptr_t)out;
    prdt[1] = 0;
    prdt[2] = 0;
    prdt[3] = (count * 512 - 1) | 0x80000000u;

    uint32_t *cmd = (uint32_t *)ahci_clb;
    int issued = 0;
    for (int try_ = 0; try_ < 3 && !issued; try_++) {
        if (try_ > 0) {
            reg_wr(base + 0x38, 0);
            for (int i = 0; i < 500 && (reg_rd(base + 0x38) & 1u); i++) delay(10);
        }
        cmd[0] = 5u | (1u << 16) | (write ? (1u << 6) : 0u);
        cmd[1] = 1u;
        cmd[2] = (uint32_t)(uintptr_t)ahci_ctab;
        cmd[3] = 0;

        reg_wr(base + 0x10, 0xFFFFFFFFu);
        reg_wr(base + 0x38, 1);
        for (int i = 0; i < 20000 && (reg_rd(base + 0x38) & 1u); i++) delay(10);
        if (!(reg_rd(base + 0x38) & 1u)) issued = 1;
    }
    if (!issued) { ahci_last_err = 2; return -2; }

    uint32_t tfd = reg_rd(base + 0x20);
    if ((tfd & 0x01u) || (tfd & 0x08u)) { ahci_last_err = 3; return -3; }
    if (write) { st_writes++; st_wbytes += (uint64_t)count * 512u; }
    else { st_reads++; st_rbytes += (uint64_t)count * 512u; }
    return 0;
}

int ahci_read_sector(int p, uint32_t lba, uint8_t *out) {
    return ahci_rw(p, lba, 1, out, 0);
}

int ahci_rw_block(int port, uint32_t block, void *buf, int write) {
    if (port_count <= 0 || port >= port_count) return -1;
    return ahci_rw(port_map[port], block * 8, 8, (uint8_t *)buf, write);
}

int ahci_read_block(uint32_t block, void *buf) {
    if (port_count <= 0) return -1;
    return ahci_rw(port_map[0], block * 8, 8, (uint8_t *)buf, 0);
}

int ahci_write_block(uint32_t block, const void *buf) {
    if (port_count <= 0) return -1;
    return ahci_rw(port_map[0], block * 8, 8, (uint8_t *)buf, 1);
}

int ahci_ports(void) { return port_count; }

int ahci_sig(int port) {
    if (port < 0 || port > 31) return -1;
    return (int)(reg_rd(0x100 + 0x80 * (uint32_t)port + 0x24) & 0xFF);
}
