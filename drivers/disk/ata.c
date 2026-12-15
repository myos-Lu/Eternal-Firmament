#include "ata.h"
#include "ahci.h"
#include "efk.h"

#define ATA_PRIMARY_BASE    0x1F0
#define ATA_PRIMARY_CTRL    0x3F6
#define ATA_SECONDARY_BASE  0x170
#define ATA_SECONDARY_CTRL  0x376

#define ATA_REG_DATA   0
#define ATA_REG_ERROR  1
#define ATA_REG_SECCNT 2
#define ATA_REG_LBA0   3
#define ATA_REG_LBA1   4
#define ATA_REG_LBA2   5
#define ATA_REG_DRIVE  6
#define ATA_REG_STATUS 7
#define ATA_REG_CMD    7

#define ATA_SR_BSY  0x80
#define ATA_SR_DRDY 0x40
#define ATA_SR_DF   0x20
#define ATA_SR_DRQ  0x08
#define ATA_SR_ERR  0x01

#define ATA_CMD_READ_PIO  0x20
#define ATA_CMD_WRITE_PIO 0x30
#define ATA_CMD_FLUSH     0xE7

#define SECTORS_PER_BLOCK 8

struct ata_slot { uint16_t base; uint16_t ctrl; uint8_t drive; };

static struct ata_slot g_slot[4];
static int      g_count;

static uint16_t g_base;
static uint16_t g_ctrl;
static uint8_t  g_drive;
static int      g_ready;
static uint64_t pio_reads, pio_writes, pio_rbytes, pio_wbytes;
static int      g_ahci = -1;
static int      g_ahci_n;

static uint8_t *g_ram;
static uint32_t g_ram_blocks;

static uint16_t inw(uint16_t port) {
    uint16_t v;
    __asm__ volatile ("inw %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

static void outw(uint16_t port, uint16_t v) {
    __asm__ volatile ("outw %0, %1" : : "a"(v), "Nd"(port));
}

static void outb_(uint16_t port, uint8_t v) {
    __asm__ volatile ("outb %0, %1" : : "a"(v), "Nd"(port));
}

static uint8_t inb_(uint16_t port) {
    uint8_t v;
    __asm__ volatile ("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

static void ata_delay(uint16_t ctrl) {
    for (int i = 0; i < 4; i++) inb_(ctrl);
}

static int ata_wait(uint16_t base, uint16_t ctrl, int want_drq) {
    for (int i = 0; i < 1000000; i++) {
        uint8_t st = inb_(base + ATA_REG_STATUS);
        if (st == 0xFF) return -1;
        if (!(st & ATA_SR_BSY)) {
            if (st & ATA_SR_ERR) return -1;
            if (!want_drq) return 0;
            if (st & ATA_SR_DRQ) return 0;
        }
        ata_delay(ctrl);
    }
    return -1;
}

static int ata_start(uint32_t lba, uint8_t count, uint8_t cmd) {
    if (ata_wait(g_base, g_ctrl, 0) != 0) return -1;
    outb_(g_base + ATA_REG_DRIVE, (uint8_t)(g_drive | ((lba >> 24) & 0x0F)));
    ata_delay(g_ctrl);

    outb_(g_base + ATA_REG_SECCNT, count);
    outb_(g_base + ATA_REG_LBA0, (uint8_t)(lba & 0xFF));
    outb_(g_base + ATA_REG_LBA1, (uint8_t)((lba >> 8) & 0xFF));
    outb_(g_base + ATA_REG_LBA2, (uint8_t)((lba >> 16) & 0xFF));
    outb_(g_base + ATA_REG_CMD, cmd);

    return 0;
}

static int ata_identify(uint16_t base, uint16_t ctrl, uint8_t drive) {
    outb_(base + ATA_REG_DRIVE, drive);
    ata_delay(ctrl);
    outb_(base + ATA_REG_SECCNT, 0);
    outb_(base + ATA_REG_LBA0, 0);
    outb_(base + ATA_REG_LBA1, 0);
    outb_(base + ATA_REG_LBA2, 0);
    outb_(base + ATA_REG_CMD, 0xEC);
    ata_delay(ctrl);

    uint8_t st = inb_(base + ATA_REG_STATUS);
    if (st == 0) return 0;
    if (st == 0xFF) return 0;

    for (int i = 0; i < 1000000; i++) {
        st = inb_(base + ATA_REG_STATUS);
        if (st & ATA_SR_BSY) { ata_delay(ctrl); continue; }
        if (st & (ATA_SR_ERR | ATA_SR_DF)) return 0;
        if (st & ATA_SR_DRQ) break;
        ata_delay(ctrl);
    }
    if (!(st & ATA_SR_DRQ)) return 0;

    for (int i = 0; i < 256; i++) (void)inw(base + ATA_REG_DATA);
    return 1;
}

int ata_init(void) {
    static const uint16_t bases[2] = { ATA_PRIMARY_BASE, ATA_SECONDARY_BASE };
    static const uint16_t ctrls[2] = { ATA_PRIMARY_CTRL, ATA_SECONDARY_CTRL };
    static const uint8_t drives[2] = { 0xE0, 0xF0 };

    g_count = 0;
    g_ready = 0;
    g_ahci = -1;
    g_ahci_n = 0;
    outb_(0xA1, (uint8_t)(inb_(0xA1) | 0x40));
    for (int c = 0; c < 2; c++) {
        for (int d = 0; d < 2; d++) {
            if (!ata_identify(bases[c], ctrls[c], drives[d])) continue;
            g_slot[g_count].base = bases[c];
            g_slot[g_count].ctrl = ctrls[c];
            g_slot[g_count].drive = drives[d];
            g_count++;
        }
    }
    if (g_count == 0) {
        if (ahci_ports() <= 0) return -1;
        g_ahci_n = ahci_ports();
        ata_select(0);
        return 0;
    }
    ata_select(0);
    return 0;
}

int ata_ram_enable(uint32_t blocks) {
    uint64_t bytes = (uint64_t)blocks * ATA_BLOCK_SIZE;
    uint64_t pages = (bytes + 4095) / 4096;
    uintptr_t phys = pmm_alloc_pages((size_t)pages);
    if (!phys) return -1;
    uint64_t *w = (uint64_t *)phys;
    for (uint64_t i = 0; i < bytes / 8; i++) w[i] = 0;
    g_ram = (uint8_t *)phys;
    g_ram_blocks = blocks;
    g_count = 1;
    g_ahci = -1;
    g_ahci_n = 1;
    g_ready = 0;
    return 0;
}

int ata_is_ram(void) { return g_ram != 0; }

int ata_count(void) { return g_ram ? 1 : (g_count > 0 ? g_count : g_ahci_n); }

void ata_select(int idx) {
    if (g_ram) return;
    if (g_count == 0) {
        if (idx >= 0 && idx < g_ahci_n) g_ahci = idx;
        return;
    }
    if (idx < 0 || idx >= g_count) return;
    g_base = g_slot[idx].base;
    g_ctrl = g_slot[idx].ctrl;
    g_drive = g_slot[idx].drive;
    g_ready = 1;
}

int ata_read_block(uint32_t block, void *buf) {
    if (g_ram) {
        if (block >= g_ram_blocks) return -1;
        uint64_t *d = (uint64_t *)buf;
        const uint64_t *s = (const uint64_t *)(g_ram + (uint64_t)block * ATA_BLOCK_SIZE);
        for (uint32_t i = 0; i < ATA_BLOCK_SIZE / 8; i++) d[i] = s[i];
        return 0;
    }
    if (g_ahci >= 0) return ahci_rw_block(g_ahci, block, buf, 0);
    if (!g_ready) return -1;
    uint16_t base = g_base;
    uint16_t ctrl = g_ctrl;
    uint32_t lba = block * SECTORS_PER_BLOCK;
    uint16_t *dst = (uint16_t *)buf;

    for (int s = 0; s < SECTORS_PER_BLOCK; s++) {
        int ok = 0;
        for (int a = 0; a < 3 && !ok; a++) {
            if (ata_start(lba + s, 1, ATA_CMD_READ_PIO) != 0) continue;
            if (ata_wait(base, ctrl, 1) == 0) ok = 1;
        }
        if (!ok) return -1;
        for (int i = 0; i < 256; i++) dst[s * 256 + i] = inw(base + ATA_REG_DATA);
        if (ata_wait(base, ctrl, 0) != 0) return -1;
    }
    pio_reads++;
    pio_rbytes += ATA_BLOCK_SIZE;
    return 0;
}

void blk_stats(uint64_t *reads, uint64_t *writes, uint64_t *rbytes, uint64_t *wbytes) {
    uint64_t ar = 0, aw = 0, arb = 0, awb = 0;
    ahci_stats(&ar, &aw, &arb, &awb);
    if (reads)  *reads  = ar + pio_reads;
    if (writes) *writes = aw + pio_writes;
    if (rbytes) *rbytes = arb + pio_rbytes;
    if (wbytes) *wbytes = awb + pio_wbytes;
}

int ata_write_block(uint32_t block, const void *buf) {
    if (g_ram) {
        if (block >= g_ram_blocks) return -1;
        const uint64_t *s = (const uint64_t *)buf;
        uint64_t *d = (uint64_t *)(g_ram + (uint64_t)block * ATA_BLOCK_SIZE);
        for (uint32_t i = 0; i < ATA_BLOCK_SIZE / 8; i++) d[i] = s[i];
        return 0;
    }
    if (g_ahci >= 0) return ahci_rw_block(g_ahci, block, (void *)buf, 1);
    if (!g_ready) return -1;
    uint16_t base = g_base;
    uint16_t ctrl = g_ctrl;
    uint32_t lba = block * SECTORS_PER_BLOCK;
    const uint16_t *src = (const uint16_t *)buf;

    for (int s = 0; s < SECTORS_PER_BLOCK; s++) {
        int ok = 0;
        for (int a = 0; a < 3 && !ok; a++) {
            if (ata_start(lba + s, 1, ATA_CMD_WRITE_PIO) != 0) continue;
            if (ata_wait(base, ctrl, 1) == 0) ok = 1;
        }
        if (!ok) {
            serial_write("ata: wr wait fail blk ");
            serial_print_hex(block);
            serial_write(" sec ");
            serial_print_hex(s);
            serial_write(" st ");
            serial_print_hex(inb_(base + ATA_REG_STATUS));
            serial_write(" er ");
            serial_print_hex(inb_(base + ATA_REG_ERROR));
            serial_write("\n");
            return -1;
        }
        for (int i = 0; i < 256; i++) outw(base + ATA_REG_DATA, src[s * 256 + i]);
        if (ata_wait(base, ctrl, 0) != 0) return -1;
    }

    {
        static uint8_t chk[4096];
        if (ata_read_block(block, chk) != 0) return -1;
        int bad = 0;
        for (int i = 0; i < 4096; i++) if (chk[i] != ((const uint8_t *)buf)[i]) bad++;
        if (bad) {
            serial_write("ata: verify fail blk ");
            serial_print_hex(block);
            serial_write(" bad ");
            serial_print_hex(bad);
            serial_write("\n");
            return -1;
        }
    }
    pio_writes++;
    pio_wbytes += ATA_BLOCK_SIZE;
    return 0;
}

int ata_flush(void) {
    if (g_ram) return 0;
    uint16_t base = g_base;
    uint16_t ctrl = g_ctrl;

    outb_(base + ATA_REG_DRIVE, g_drive);
    ata_delay(ctrl);
    outb_(base + ATA_REG_CMD, ATA_CMD_FLUSH);
    return ata_wait(base, ctrl, 0);
}
