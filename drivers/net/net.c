#include "efk.h"
#include "paging.h"
#include "net.h"
#include "../../kernel/ast/ast.h"

extern void serial_write(const char *s);
extern void serial_print_hex(uint64_t val);
extern uintptr_t pmm_alloc_page(void);

#define R_MAC0       0x00
#define R_TXSTATUS0  0x10
#define R_TXADDR0    0x20
#define R_RXBUF      0x30
#define R_CHIPCMD    0x37
#define R_RXBUFP     0x38
#define R_RXBUFADDR  0x3A
#define R_IRQMASK    0x3C
#define R_IRQSTATUS  0x3E
#define R_TXCONFIG   0x40
#define R_RXCONFIG   0x44
#define R_CFG9346    0x50
#define R_CONFIG1    0x52

#define CMD_RX_EN    0x08
#define CMD_TX_EN    0x04
#define CMD_RESET    0x10
#define CMD_BUFE     0x01

static uint16_t iob;
static uint8_t mac_addr[6];
static uint8_t *rx_ring;
static uint32_t rx_size;
static uint8_t *tx_buf;
static uint32_t local_ip = NET_IP(10, 0, 2, 15);
static uint32_t gw_ip = NET_IP(10, 0, 2, 2);
static uint8_t gw_mac[6];
static uint8_t gw_hw[6];
static int gw_ok;
static int ready;
static uint32_t tx_cur;
static uint32_t rx_pos;
static uint8_t pci_bus, pci_dev, pci_fn;

static inline void outb_(uint16_t port, uint8_t v) {
    __asm__ volatile ("outb %0, %1" : : "a"(v), "Nd"(port));
}
static inline uint8_t inb_(uint16_t port) {
    uint8_t v;
    __asm__ volatile ("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}
static inline void outw_(uint16_t port, uint16_t v) {
    __asm__ volatile ("outw %0, %1" : : "a"(v), "Nd"(port));
}
static inline uint16_t inw_(uint16_t port) {
    uint16_t v;
    __asm__ volatile ("inw %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}
static inline void outl_(uint16_t port, uint32_t v) {
    __asm__ volatile ("outl %0, %1" : : "a"(v), "Nd"(port));
}
static inline uint32_t inl_(uint16_t port) {
    uint32_t v;
    __asm__ volatile ("inl %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

static uint32_t pci_read(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg) {
    outl_(0xCF8, 0x80000000u | ((uint32_t)bus << 16) | ((uint32_t)dev << 11) |
                 ((uint32_t)fn << 8) | (reg & 0xFC));
    return inl_(0xCFC);
}

static void pci_write(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg, uint32_t v) {
    outl_(0xCF8, 0x80000000u | ((uint32_t)bus << 16) | ((uint32_t)dev << 11) |
                 ((uint32_t)fn << 8) | (reg & 0xFC));
    outl_(0xCFC, v);
}

static const char *hex2(uint8_t v) {
    static char b[3];
    const char *h = "0123456789abcdef";
    b[0] = h[(v >> 4) & 0xF];
    b[1] = h[v & 0xF];
    b[2] = 0;
    return b;
}

static uint64_t rdtsc(void) {
    uint32_t lo, hi;
    __asm__ volatile ("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

static void delay(uint32_t loops) {
    for (volatile uint32_t i = 0; i < loops; i++) { }
}

static void pit_delay(uint32_t ms) {
    while (ms) {
        uint32_t chunk = ms > 50 ? 50 : ms;
        outb_(0x43, 0xB0);
        outb_(0x42, 0xFF);
        outb_(0x42, 0xFF);
        uint8_t v = inb_(0x61);
        outb_(0x61, (uint8_t)((v & ~3) | 3));
        while (!(inb_(0x61) & 0x20)) { }
        ms -= chunk;
    }
}

static uint16_t csum16(const uint8_t *p, int len) {
    uint32_t sum = 0;
    for (int i = 0; i + 1 < len; i += 2) sum += ((uint32_t)p[i] << 8) | p[i + 1];
    if (len & 1) sum += (uint32_t)p[len - 1] << 8;
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return (uint16_t)~sum;
}

int net_init(void) {
    uint8_t bus = 0, dev = 0, fn = 0;
    uint32_t bar0 = 0;
    int found = 0;

    for (uint32_t b = 0; b < 256 && !found; b++) {
        for (uint32_t d = 0; d < 32 && !found; d++) {
            for (uint32_t f = 0; f < 8 && !found; f++) {
                uint32_t id = pci_read(b, d, f, 0);
                if (id == 0x813910ECu) {
                    bus = b; dev = d; fn = f;
                    bar0 = pci_read(b, d, f, 0x10);
                    found = 1;
                }
            }
        }
    }
    if (!found) {
        serial_write("NET: no rtl8139 found\r\n");
        return -1;
    }
    pci_bus = bus; pci_dev = dev; pci_fn = fn;
    iob = (uint16_t)(bar0 & 0xFFFC);
    pci_write(bus, dev, fn, 0x04, pci_read(bus, dev, fn, 0x04) | 0x0007);

    for (int i = 0; i < 6; i++) mac_addr[i] = inb_(iob + R_MAC0 + i);

    outb_(iob + R_CHIPCMD, CMD_RESET);
    for (int i = 0; i < 100000 && (inb_(iob + R_CHIPCMD) & CMD_RESET); i++) delay(10);

    outb_(iob + R_CFG9346, 0xC0);
    outb_(iob + R_CONFIG1, 0x00);
    outb_(iob + R_CFG9346, 0x00);

    rx_size = 32768;
    rx_ring = (uint8_t *)(uintptr_t)pmm_alloc_page();
    uint8_t *base = rx_ring;
    int ok_pages = 1;
    for (uint32_t i = 1; i < rx_size / 4096; i++) {
        uint8_t *p = (uint8_t *)(uintptr_t)pmm_alloc_page();
        if (p != base + i * 4096) { ok_pages = 0; break; }
    }
    if (!ok_pages || (((uintptr_t)rx_ring) & 0xFFF)) {
        serial_write("NET: rx ring not contiguous\r\n");
        return -1;
    }
    tx_buf = (uint8_t *)(uintptr_t)pmm_alloc_page();

    outl_(iob + R_RXBUF, (uint32_t)(uintptr_t)rx_ring);
    outb_(iob + R_CHIPCMD, 0x00);
    outl_(iob + R_RXCONFIG, 0x0000100Fu);
    outw_(iob + R_RXBUFP, 0xFFF0);
    outl_(iob + R_TXCONFIG, 0x03000700);
    outw_(iob + R_IRQMASK, 0x0000);
    outw_(iob + R_IRQSTATUS, 0xFFFF);
    outb_(iob + R_CHIPCMD, CMD_RX_EN | CMD_TX_EN);
    pit_delay(1200);

    tx_cur = 0;
    ready = (inb_(iob + R_CHIPCMD) & CMD_RX_EN) != 0;

    serial_write("NET: rtl8139 up, mac ");
    for (int i = 0; i < 6; i++) {
        if (i) serial_write(":");
        serial_write(hex2(mac_addr[i]));
    }
    serial_write(ready ? " link ok\r\n" : " link down\r\n");
    return ready ? 0 : -1;
}

static uint64_t st_rx_pkt, st_rx_byte, st_tx_pkt, st_tx_byte;

void net_stats(struct net_stat *out) {
    out->rx_packets = st_rx_pkt;
    out->rx_bytes = st_rx_byte;
    out->tx_packets = st_tx_pkt;
    out->tx_bytes = st_tx_byte;
}

int net_up(void) { return ready; }
void net_mac(uint8_t out[6]) { for (int i = 0; i < 6; i++) out[i] = mac_addr[i]; }
uint32_t net_ip(void) { return local_ip; }
uint32_t net_gateway(void) { return gw_ip; }

static void net_send(const uint8_t *frame, int len) {
    uint32_t slot = tx_cur;
    uint16_t status_port = (uint16_t)(iob + R_TXSTATUS0 + slot * 4);
    for (int i = 0; i < len; i++) tx_buf[i] = frame[i];
    outl_(iob + R_TXADDR0 + slot * 4, (uint32_t)(uintptr_t)tx_buf);
    outl_(status_port, (uint32_t)len);

    for (int spin = 0; spin < 200000; spin++) {
        uint32_t st = inl_(status_port);
        if (st & 0x8000) break;
        if (st & 0x4000) break;
        delay(10);
    }
    tx_cur = (tx_cur + 1) & 3;
    st_tx_pkt++;
    st_tx_byte += (uint64_t)len;
}

static int net_recv(uint8_t *out, int max) {
    uint16_t cbr = inw_(iob + R_RXBUFADDR);
    if (((uint32_t)cbr & (rx_size - 1)) == rx_pos) return 0;

    uint16_t status = (uint16_t)(rx_ring[(rx_pos + 0) & (rx_size - 1)] |
                                 (rx_ring[(rx_pos + 1) & (rx_size - 1)] << 8));
    uint16_t len = (uint16_t)(rx_ring[(rx_pos + 2) & (rx_size - 1)] |
                              (rx_ring[(rx_pos + 3) & (rx_size - 1)] << 8));
    if (!(status & 0x01) || len < 4 || len > 1518) {
        rx_pos = (uint32_t)cbr & (rx_size - 1);
        return 0;
    }

    int n = len - 4;
    if (n > max) n = max;
    for (int i = 0; i < n; i++)
        out[i] = rx_ring[(rx_pos + 4 + (uint32_t)i) & (rx_size - 1)];

    st_rx_pkt++;
    st_rx_byte += (uint64_t)n;
    rx_pos = (rx_pos + 4 + ((len + 3) & ~3u)) & (rx_size - 1);
    outw_(iob + R_RXBUFP, (uint16_t)(rx_pos - 16));
    return n;
}

static int arp_lookup(uint32_t ip) {
    uint8_t f[42];
    for (int i = 0; i < 6; i++) f[i] = 0xFF;
    for (int i = 0; i < 6; i++) f[6 + i] = mac_addr[i];
    f[12] = 0x08; f[13] = 0x06;
    f[14] = 0x00; f[15] = 0x01;
    f[16] = 0x08; f[17] = 0x00;
    f[18] = 6; f[19] = 4;
    f[20] = 0x00; f[21] = 0x01;
    for (int i = 0; i < 6; i++) f[22 + i] = mac_addr[i];
    f[28] = (uint8_t)(local_ip & 0xFF);
    f[29] = (uint8_t)((local_ip >> 8) & 0xFF);
    f[30] = (uint8_t)((local_ip >> 16) & 0xFF);
    f[31] = (uint8_t)((local_ip >> 24) & 0xFF);
    for (int i = 0; i < 6; i++) f[32 + i] = 0;
    f[38] = (uint8_t)(ip & 0xFF);
    f[39] = (uint8_t)((ip >> 8) & 0xFF);
    f[40] = (uint8_t)((ip >> 16) & 0xFF);
    f[41] = (uint8_t)((ip >> 24) & 0xFF);

    uint8_t rbuf[600];
    for (int t = 0; t < 40; t++) {
        net_send(f, 42);
        for (int k = 0; k < 8; k++) {
            int n = net_recv(rbuf, 600);
            if (n >= 42 && rbuf[12] == 0x08 && rbuf[13] == 0x06 && rbuf[21] == 0x02) {
                uint32_t spa = (uint32_t)rbuf[28] | ((uint32_t)rbuf[29] << 8) |
                               ((uint32_t)rbuf[30] << 16) | ((uint32_t)rbuf[31] << 24);
                if (spa == ip) {
                    for (int i = 0; i < 6; i++) gw_mac[i] = rbuf[22 + i];
                    return 0;
                }
            }
            delay(20000);
        }
    }
    serial_write("NET: arp timeout\r\n");
    return -1;
}

static int set_peer_mac(uint32_t ip) {
    if ((ip & 0x00FFFFFFu) == 0x0002000Au) return arp_lookup(ip);
    if (!gw_ok) {
        if (arp_lookup(gw_ip) != 0) return -1;
        for (int i = 0; i < 6; i++) gw_hw[i] = gw_mac[i];
        gw_ok = 1;
    }
    for (int i = 0; i < 6; i++) gw_mac[i] = gw_hw[i];
    return 0;
}

int net_ping(uint32_t ip, uint64_t *cycles) {
    if (!ready) return -2;
    if (set_peer_mac(ip) != 0) return -3;

    uint8_t f[98];
    for (int i = 0; i < 6; i++) f[i] = gw_mac[i];
    for (int i = 0; i < 6; i++) f[6 + i] = mac_addr[i];
    f[12] = 0x08; f[13] = 0x00;

    f[14] = 0x45; f[15] = 0;
    f[16] = 0; f[17] = 36;
    f[18] = 0; f[19] = 0;
    f[20] = 0; f[21] = 0;
    f[22] = 64;
    f[23] = 1;
    f[24] = 0; f[25] = 0;
    f[26] = (uint8_t)(local_ip & 0xFF);
    f[27] = (uint8_t)((local_ip >> 8) & 0xFF);
    f[28] = (uint8_t)((local_ip >> 16) & 0xFF);
    f[29] = (uint8_t)((local_ip >> 24) & 0xFF);
    f[30] = (uint8_t)(ip & 0xFF);
    f[31] = (uint8_t)((ip >> 8) & 0xFF);
    f[32] = (uint8_t)((ip >> 16) & 0xFF);
    f[33] = (uint8_t)((ip >> 24) & 0xFF);
    uint16_t ipc = csum16(&f[14], 20);
    f[24] = (uint8_t)(ipc >> 8);
    f[25] = (uint8_t)(ipc & 0xFF);

    f[34] = 8; f[35] = 0;
    f[36] = 0; f[37] = 0;
    f[38] = 0x45; f[39] = 0x46;
    f[40] = 0; f[41] = 1;
    f[42] = 'E'; f[43] = 'F'; f[44] = 'O';
    f[45] = 'S'; f[46] = ' '; f[47] = 'p'; f[48] = 'i'; f[49] = 'n';
    uint16_t icc = csum16(&f[34], 16);
    f[36] = (uint8_t)(icc >> 8);
    f[37] = (uint8_t)(icc & 0xFF);

    uint64_t t0 = rdtsc();
    uint8_t rbuf[600];
    for (int t = 0; t < 30; t++) {
        net_send(f, 14 + 20 + 16);
        for (int k = 0; k < 10; k++) {
            int n = net_recv(rbuf, 600);
            if (n >= 42 && rbuf[12] == 0x08 && rbuf[13] == 0x00 && rbuf[23] == 1) {
                int ihl = (rbuf[14] & 0x0F) * 4;
                if (n >= 14 + ihl + 8 && rbuf[14 + ihl] == 0 &&
                    rbuf[14 + ihl + 4] == 0x45 && rbuf[14 + ihl + 5] == 0x46 &&
                    rbuf[14 + ihl + 6] == 0 && rbuf[14 + ihl + 7] == 1) {
                    if (cycles) *cycles = rdtsc() - t0;
                    return 0;
                }
            }
            delay(20000);
        }
    }
    return -1;
}
static int ip_build(uint8_t *f, uint32_t dst, uint8_t proto, int payload_len) {
    uint32_t tot = 20u + (uint32_t)payload_len;
    for (int i = 0; i < 6; i++) f[i] = gw_mac[i];
    for (int i = 0; i < 6; i++) f[6 + i] = mac_addr[i];
    f[12] = 0x08; f[13] = 0x00;
    f[14] = 0x45; f[15] = 0;
    f[16] = (uint8_t)(tot >> 8); f[17] = (uint8_t)(tot & 0xFF);
    f[18] = 0; f[19] = 0;
    f[20] = 0; f[21] = 0;
    f[22] = 64; f[23] = proto;
    f[24] = 0; f[25] = 0;
    f[26] = (uint8_t)(local_ip & 0xFF);
    f[27] = (uint8_t)((local_ip >> 8) & 0xFF);
    f[28] = (uint8_t)((local_ip >> 16) & 0xFF);
    f[29] = (uint8_t)((local_ip >> 24) & 0xFF);
    f[30] = (uint8_t)(dst & 0xFF);
    f[31] = (uint8_t)((dst >> 8) & 0xFF);
    f[32] = (uint8_t)((dst >> 16) & 0xFF);
    f[33] = (uint8_t)((dst >> 24) & 0xFF);
    uint16_t ipc = csum16(&f[14], 20);
    f[24] = (uint8_t)(ipc >> 8); f[25] = (uint8_t)(ipc & 0xFF);
    return 14 + (int)tot;
}

static uint16_t udp_csum(uint32_t src, uint32_t dst, const uint8_t *udp, int len) {
    uint8_t ph[12];
    ph[0] = (uint8_t)(src & 0xFF); ph[1] = (uint8_t)((src >> 8) & 0xFF);
    ph[2] = (uint8_t)((src >> 16) & 0xFF); ph[3] = (uint8_t)((src >> 24) & 0xFF);
    ph[4] = (uint8_t)(dst & 0xFF); ph[5] = (uint8_t)((dst >> 8) & 0xFF);
    ph[6] = (uint8_t)((dst >> 16) & 0xFF); ph[7] = (uint8_t)((dst >> 24) & 0xFF);
    ph[8] = 0; ph[9] = 17;
    ph[10] = (uint8_t)((len >> 8) & 0xFF); ph[11] = (uint8_t)(len & 0xFF);
    uint32_t sum = 0;
    for (int i = 0; i < 12; i += 2) sum += ((uint32_t)ph[i] << 8) | ph[i + 1];
    for (int i = 0; i + 1 < len; i += 2) sum += ((uint32_t)udp[i] << 8) | udp[i + 1];
    if (len & 1) sum += (uint32_t)udp[len - 1] << 8;
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    uint16_t r = (uint16_t)~sum;
    return r ? r : 0xFFFF;
}

int net_udp_send(uint32_t ip, uint16_t sport, uint16_t dport, const uint8_t *data, int len) {
    if (!ready || len < 0 || len > 1200) return -2;
    if (set_peer_mac(ip) != 0) return -3;
    uint8_t f[1500];
    int total = ip_build(f, ip, 17, 8 + len);
    int ulen = 8 + len;
    uint8_t *u = &f[14 + 20];
    u[0] = (uint8_t)(sport >> 8); u[1] = (uint8_t)(sport & 0xFF);
    u[2] = (uint8_t)(dport >> 8); u[3] = (uint8_t)(dport & 0xFF);
    u[4] = (uint8_t)(ulen >> 8); u[5] = (uint8_t)(ulen & 0xFF);
    u[6] = 0; u[7] = 0;
    for (int i = 0; i < len; i++) u[8 + i] = data[i];
    uint16_t uc = udp_csum(local_ip, ip, u, ulen);
    u[6] = (uint8_t)(uc >> 8); u[7] = (uint8_t)(uc & 0xFF);
    net_send(f, total);
    return 0;
}

int net_udp_recv(uint16_t port, uint8_t *out, int max, int tries) {
    uint8_t rbuf[700];
    for (int t = 0; t < tries; t++) {
        int n = net_recv(rbuf, 700);
        if (n >= 42 && rbuf[12] == 0x08 && rbuf[13] == 0x00 && rbuf[23] == 17) {
            int ihl = (rbuf[14] & 0x0F) * 4;
            int off = 14 + ihl;
            if (n < off + 8) continue;
            uint16_t dp = (uint16_t)(((uint16_t)rbuf[off + 2] << 8) | rbuf[off + 3]);
            if (dp != port) continue;
            int ulen = (int)(((uint16_t)rbuf[off + 4] << 8) | rbuf[off + 5]);
            int pay = ulen - 8;
            if (pay < 0 || off + 8 + pay > n) continue;
            if (pay > max) pay = max;
            for (int i = 0; i < pay; i++) out[i] = rbuf[off + 8 + i];
            return pay;
        }
        delay(20000);
    }
    return -1;
}

int net_dns_a(const char *name, uint32_t *out_ip) {
    if (!ready || !name) return -2;
    uint32_t dns_ip = NET_IP(10, 0, 2, 3);
    uint8_t q[300];
    int n = 0;
    static uint16_t qid = 0x4D59;
    qid++;
    q[n++] = (uint8_t)(qid >> 8); q[n++] = (uint8_t)(qid & 0xFF);
    q[n++] = 0x01; q[n++] = 0x00;
    q[n++] = 0; q[n++] = 1;
    q[n++] = 0; q[n++] = 0;
    q[n++] = 0; q[n++] = 0;
    q[n++] = 0; q[n++] = 0;
    const char *p = name;
    while (*p) {
        int lab = 0;
        while (p[lab] && p[lab] != '.' && lab < 63) lab++;
        if (lab == 0) return -4;
        q[n++] = (uint8_t)lab;
        for (int i = 0; i < lab; i++) q[n++] = (uint8_t)p[i];
        p += lab;
        if (*p == '.') p++;
    }
    q[n++] = 0;
    q[n++] = 0; q[n++] = 1;
    q[n++] = 0; q[n++] = 1;

    if (net_udp_send(dns_ip, 5353, 53, q, n) != 0) return -3;

    uint8_t r[600];
    if (net_udp_recv(5353, r, 600, 200) < 0) return -1;
    if (r[0] != q[0] || r[1] != q[1]) return -5;
    if (!(r[2] & 0x80)) return -5;
    int qd = (int)(((uint16_t)r[4] << 8) | r[5]);
    int an = (int)(((uint16_t)r[6] << 8) | r[7]);
    int pos = 12;
    for (int i = 0; i < qd; i++) {
        while (pos < 600 && r[pos]) {
            if ((r[pos] & 0xC0) == 0xC0) { pos += 2; break; }
            pos += r[pos] + 1;
        }
        if (pos < 600 && r[pos] == 0) pos++;
        pos += 4;
    }
    for (int i = 0; i < an && pos + 10 < 600; i++) {
        if ((r[pos] & 0xC0) == 0xC0) pos += 2;
        else { while (pos < 600 && r[pos]) pos += r[pos] + 1; pos++; }
        int type = (int)(((uint16_t)r[pos] << 8) | r[pos + 1]);
        int cls = (int)(((uint16_t)r[pos + 2] << 8) | r[pos + 3]);
        int rdlen = (int)(((uint16_t)r[pos + 8] << 8) | r[pos + 9]);
        pos += 10;
        if (type == 1 && cls == 1 && rdlen == 4) {
            uint32_t ip = (uint32_t)r[pos] | ((uint32_t)r[pos + 1] << 8) |
                          ((uint32_t)r[pos + 2] << 16) | ((uint32_t)r[pos + 3] << 24);
            if (out_ip) *out_ip = ip;
            return 0;
        }
        pos += rdlen;
    }
    return -6;
}

static uint32_t tcp_lip;
static uint16_t tcp_lport;
static uint16_t tcp_rport;
static uint32_t tcp_seq;
static uint32_t tcp_ack;
static uint32_t tcp_peer_seq;
static int tcp_state;

static uint16_t tcp_csum(uint32_t src, uint32_t dst, const uint8_t *seg, int len) {
    uint8_t ph[12];
    ph[0] = (uint8_t)(src & 0xFF); ph[1] = (uint8_t)((src >> 8) & 0xFF);
    ph[2] = (uint8_t)((src >> 16) & 0xFF); ph[3] = (uint8_t)((src >> 24) & 0xFF);
    ph[4] = (uint8_t)(dst & 0xFF); ph[5] = (uint8_t)((dst >> 8) & 0xFF);
    ph[6] = (uint8_t)((dst >> 16) & 0xFF); ph[7] = (uint8_t)((dst >> 24) & 0xFF);
    ph[8] = 0; ph[9] = 6;
    ph[10] = (uint8_t)((len >> 8) & 0xFF); ph[11] = (uint8_t)(len & 0xFF);
    uint32_t sum = 0;
    for (int i = 0; i < 12; i += 2) sum += ((uint32_t)ph[i] << 8) | ph[i + 1];
    uint32_t v = 0;
    for (int i = 0; i < len; i += 2) {
        v = ((uint32_t)seg[i] << 8);
        if (i + 1 < len) v |= seg[i + 1];
        sum += v;
    }
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    uint16_t r = (uint16_t)~sum;
    return r ? r : 0xFFFF;
}

static int tcp_xmit(uint32_t ip, uint16_t sport, uint16_t dport, uint32_t seq,
                    uint32_t ack, uint8_t flags, const uint8_t *data, int len) {
    static uint8_t f[1500];
    int total = ip_build(f, ip, 6, 20 + len);
    uint8_t *t = &f[34];
    t[0] = (uint8_t)(sport >> 8); t[1] = (uint8_t)(sport & 0xFF);
    t[2] = (uint8_t)(dport >> 8); t[3] = (uint8_t)(dport & 0xFF);
    t[4] = (uint8_t)(seq >> 24); t[5] = (uint8_t)(seq >> 16); t[6] = (uint8_t)(seq >> 8); t[7] = (uint8_t)seq;
    t[8] = (uint8_t)(ack >> 24); t[9] = (uint8_t)(ack >> 16); t[10] = (uint8_t)(ack >> 8); t[11] = (uint8_t)ack;
    t[12] = 0x50; t[13] = flags;
    t[14] = 0xFA; t[15] = 0xF0;
    t[16] = 0; t[17] = 0; t[18] = 0; t[19] = 0;
    for (int i = 0; i < len; i++) t[20 + i] = data[i];
    uint16_t tc = tcp_csum(local_ip, ip, t, 20 + len);
    t[16] = (uint8_t)(tc >> 8); t[17] = (uint8_t)(tc & 0xFF);
    net_send(f, total);
    return 0;
}

static int tcp_scan(uint8_t *buf, int n, int want_payload, uint8_t **pay, int *paylen, uint8_t *flags_out) {
    if (n < 54 || buf[12] != 0x08 || buf[13] != 0x00 || buf[23] != 6) return 0;
    int ihl = (buf[14] & 0x0F) * 4;
    int off = 14 + ihl;
    if (n < off + 20) return 0;
    uint16_t sp = (uint16_t)(((uint16_t)buf[off] << 8) | buf[off + 1]);
    uint16_t dp = (uint16_t)(((uint16_t)buf[off + 2] << 8) | buf[off + 3]);
    if (dp != tcp_lport || sp != tcp_rport) return 0;
    uint32_t ip_total = (uint32_t)(((uint16_t)buf[16] << 8) | buf[17]);
    int doff = (buf[off + 12] >> 4) * 4;
    int plen = (int)ip_total - ihl - doff;
    if (plen < 0) return 0;
    uint32_t seq = ((uint32_t)buf[off + 4] << 24) | ((uint32_t)buf[off + 5] << 16) |
                   ((uint32_t)buf[off + 6] << 8) | buf[off + 7];
    uint32_t ack = ((uint32_t)buf[off + 8] << 24) | ((uint32_t)buf[off + 9] << 16) |
                   ((uint32_t)buf[off + 10] << 8) | buf[off + 11];
    *flags_out = buf[off + 13];
    tcp_peer_seq = seq;
    tcp_ack = ack;
    if (want_payload) {
        *pay = &buf[off + doff];
        *paylen = plen;
    }
    return 1;
}

int net_tcp_connect(uint32_t ip, uint16_t port) {
    if (!ready) return -2;
    if (set_peer_mac(ip) != 0) return -3;
    tcp_lip = ip;
    tcp_rport = port;
    tcp_lport = (uint16_t)(40001 + (ip & 0x3F));
    tcp_seq = 0x10000000u + (uint32_t)(rdtsc() & 0xFFFF);
    tcp_state = 0;
    uint8_t buf[700];
    for (int t = 0; t < 4; t++) {
        tcp_xmit(ip, tcp_lport, port, tcp_seq, 0, 0x02, 0, 0);
        for (int k = 0; k < 40; k++) {
            int n = net_recv(buf, 700);
            uint8_t fl = 0;
            if (tcp_scan(buf, n, 0, 0, 0, &fl) && (fl & 0x12) == 0x12) {
                tcp_peer_seq++;
                tcp_seq++;
                tcp_xmit(ip, tcp_lport, port, tcp_seq, tcp_peer_seq, 0x10, 0, 0);
                tcp_state = 1;
                return 0;
            }
            delay(20000);
        }
    }
    return -1;
}

int net_tcp_send(const uint8_t *data, int len) {
    if (tcp_state != 1 || len <= 0 || len > 1000) return -2;
    tcp_xmit(tcp_lip, tcp_lport, tcp_rport, tcp_seq, tcp_peer_seq, 0x18, data, len);
    tcp_seq += (uint32_t)len;
    return len;
}

int net_tcp_recv(uint8_t *out, int max, int tries) {
    if (tcp_state != 1) return -2;
    static uint8_t buf[700];
    for (int t = 0; t < tries; t++) {
        int n = net_recv(buf, 700);
        uint8_t fl = 0; uint8_t *pay = 0; int pl = 0;
        if (tcp_scan(buf, n, 1, &pay, &pl, &fl)) {
            if (fl & 0x04) {
                tcp_peer_seq++;
                tcp_xmit(tcp_lip, tcp_lport, tcp_rport, tcp_seq, tcp_peer_seq, 0x10, 0, 0);
                if (pl > 0 && (fl & 0x10)) { }
            }
            if (pl > 0) {
                tcp_peer_seq += (uint32_t)pl;
                tcp_xmit(tcp_lip, tcp_lport, tcp_rport, tcp_seq, tcp_peer_seq, 0x10, 0, 0);
                int c = pl > max ? max : pl;
                for (int i = 0; i < c; i++) out[i] = pay[i];
                return c;
            }
        }
        delay(20000);
    }
    return 0;
}

int net_tcp_close(void) {
    if (tcp_state != 1) return -2;
    uint8_t buf[700];
    tcp_xmit(tcp_lip, tcp_lport, tcp_rport, tcp_seq, tcp_peer_seq, 0x11, 0, 0);
    tcp_seq++;
    for (int k = 0; k < 40; k++) {
        int n = net_recv(buf, 700);
        uint8_t fl = 0;
        if (tcp_scan(buf, n, 0, 0, 0, &fl)) {
            if (fl & 0x10) { tcp_xmit(tcp_lip, tcp_lport, tcp_rport, tcp_seq, tcp_peer_seq, 0x10, 0, 0); break; }
        }
        delay(20000);
    }
    tcp_state = 0;
    return 0;
}

int net_http_get(uint32_t ip, uint16_t port, const char *host, const char *path,
                 char *out, int max, int *status) {
    if (net_tcp_connect(ip, port) != 0) return -3;
    static char req[512];
    int n = 0;
    const char *a = "GET "; while (*a) req[n++] = *a++;
    const char *pp = path && path[0] ? path : "/";
    while (*pp && n < 200) req[n++] = *pp++;
    const char *b = " HTTP/1.0\r\nHost: "; while (*b) req[n++] = *b++;
    const char *h = host ? host : "ef-os"; while (*h && n < 300) req[n++] = *h++;
    const char *c = "\r\nUser-Agent: EF-OS/1.0\r\nConnection: close\r\n\r\n";
    while (*c && n < 480) req[n++] = *c++;
    if (net_tcp_send((uint8_t *)req, n) != n) { net_tcp_close(); return -4; }

    static char raw[1400];
    int got = 0;
    for (int i = 0; i < 60 && got < 1200; i++) {
        int r = net_tcp_recv((uint8_t *)raw + got, 1200 - got, 40);
        if (r <= 0) break;
        got += r;
    }
    net_tcp_close();
    if (got <= 0) return -1;
    *status = 0;
    if (got > 12 && raw[0] == 'H' && raw[1] == 'T' && raw[2] == 'T' && raw[3] == 'P' && raw[4] == '/') {
        int sp = 5;
        while (sp < got && raw[sp] != ' ') sp++;
        sp++;
        for (int i = sp; i < sp + 3 && i < got; i++) {
            if (raw[i] >= '0' && raw[i] <= '9') *status = *status * 10 + (raw[i] - '0');
        }
    }
    int body = 0;
    for (int i = 0; i + 3 < got; i++) {
        if (raw[i] == '\r' && raw[i + 1] == '\n' && raw[i + 2] == '\r' && raw[i + 3] == '\n') {
            body = i + 4;
            break;
        }
    }
    int bl = got - body;
    if (body == 0) { body = 0; bl = got; }
    if (bl > max) bl = max;
    for (int i = 0; i < bl; i++) out[i] = raw[body + i];
    return bl;
}

int net_ast_probe(uint32_t ip, uint8_t level, uint32_t trace, uint64_t *cycles) {
    if (!ready) return -2;
    if (set_peer_mac(ip) != 0) return -3;

    struct asts_frame fr;
    fr.version = ASTS_VERSION;
    fr.s_flag = 0;
    fr.level = level;
    fr.r_flag = 0;
    fr.trace_id = trace;
    fr.payload_len = 4;
    uint8_t pay[4];
    pay[0] = 0xA5; pay[1] = level; pay[2] = (uint8_t)(trace & 0xFF); pay[3] = 0x5A;

    uint8_t abuf[32];
    int alen = asts_encode(abuf, (int)sizeof(abuf), &fr, pay);
    if (alen < 0) return -4;

    uint32_t tot = 20u + 8u + (uint32_t)alen;
    uint8_t f[160];
    for (int i = 0; i < 6; i++) f[i] = gw_mac[i];
    for (int i = 0; i < 6; i++) f[6 + i] = mac_addr[i];
    f[12] = 0x08; f[13] = 0x00;
    f[14] = 0x45; f[15] = 0;
    f[16] = (uint8_t)(tot >> 8); f[17] = (uint8_t)(tot & 0xFF);
    f[18] = 0; f[19] = 0;
    f[20] = 0; f[21] = 0;
    f[22] = 64;
    f[23] = 1;
    f[24] = 0; f[25] = 0;
    f[26] = (uint8_t)(local_ip & 0xFF);
    f[27] = (uint8_t)((local_ip >> 8) & 0xFF);
    f[28] = (uint8_t)((local_ip >> 16) & 0xFF);
    f[29] = (uint8_t)((local_ip >> 24) & 0xFF);
    f[30] = (uint8_t)(ip & 0xFF);
    f[31] = (uint8_t)((ip >> 8) & 0xFF);
    f[32] = (uint8_t)((ip >> 16) & 0xFF);
    f[33] = (uint8_t)((ip >> 24) & 0xFF);
    uint16_t ipc = csum16(&f[14], 20);
    f[24] = (uint8_t)(ipc >> 8); f[25] = (uint8_t)(ipc & 0xFF);

    int ilen = 8 + alen;
    f[34] = 8; f[35] = 0;
    f[36] = 0; f[37] = 0;
    f[38] = 0x45; f[39] = 0x47;
    f[40] = 0; f[41] = 2;
    for (int i = 0; i < alen; i++) f[42 + i] = abuf[i];
    uint16_t icc = csum16(&f[34], ilen);
    f[36] = (uint8_t)(icc >> 8); f[37] = (uint8_t)(icc & 0xFF);

    uint64_t t0 = rdtsc();
    uint8_t rbuf[600];
    for (int t = 0; t < 30; t++) {
        net_send(f, 14 + (int)tot);
        for (int k = 0; k < 10; k++) {
            int n = net_recv(rbuf, 600);
            if (n >= 42 && rbuf[12] == 0x08 && rbuf[13] == 0x00 && rbuf[23] == 1) {
                int ihl = (rbuf[14] & 0x0F) * 4;
                int off = 14 + ihl + 8;
                if (n < off + alen) continue;
                if (rbuf[14 + ihl] != 0 || rbuf[14 + ihl + 4] != 0x45 || rbuf[14 + ihl + 5] != 0x47) continue;
                int same = 1;
                for (int i = 0; i < alen; i++) if (rbuf[off + i] != abuf[i]) { same = 0; break; }
                if (!same) continue;
                struct asts_frame got;
                const uint8_t *gp = 0;
                if (asts_decode(&rbuf[off], alen, &got, &gp) != 0) return -5;
                if (got.level != level || got.trace_id != trace) return -5;
                if (asts_level_guard(trace, got.level) < 0) return -6;
                if (cycles) *cycles = rdtsc() - t0;
                return 0;
            }
            delay(20000);
        }
    }
    return -1;
}
