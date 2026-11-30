#include "ast.h"

extern void serial_write(const char *s);
extern void serial_print_hex(uint64_t val);

struct asts_flow {
    uint32_t trace_id;
    uint8_t  level;
    uint8_t  used;
};

#define ASTS_FLOWS 16

static struct asts_flow flows[ASTS_FLOWS];
static int asts_ok;
static int last_suite = AST_SUITE_AES256_GCM;

static uint32_t be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

int asts_encode(uint8_t *buf, int cap, struct asts_frame *f, const uint8_t *payload) {
    if (!buf || !f) return -1;
    if (cap < ASTS_HDR_LEN + (int)f->payload_len) return -1;

    buf[0] = (uint8_t)(((f->version & 0x0F) << 4) | ((f->s_flag & 0x01) << 3) | (f->level & 0x07));
    buf[1] = (uint8_t)((f->r_flag & 0x0F) << 4);
    buf[2] = 0;
    buf[3] = 0;
    put32(&buf[4], f->trace_id);
    put32(&buf[8], f->payload_len);

    for (uint32_t i = 0; i < f->payload_len; i++) buf[ASTS_HDR_LEN + i] = payload[i];
    return ASTS_HDR_LEN + (int)f->payload_len;
}

int asts_decode(const uint8_t *buf, int len, struct asts_frame *f, const uint8_t **payload) {
    if (!buf || !f || len < ASTS_HDR_LEN) return -1;
    uint8_t b0 = buf[0];
    f->version = (uint8_t)(b0 >> 4);
    f->s_flag = (uint8_t)((b0 >> 3) & 0x01);
    f->level = (uint8_t)(b0 & 0x07);
    f->r_flag = (uint8_t)(buf[1] >> 4);
    f->trace_id = be32(&buf[4]);
    f->payload_len = be32(&buf[8]);

    if (f->version != ASTS_VERSION) return -2;
    if ((int)f->payload_len > len - ASTS_HDR_LEN) return -3;
    if (payload) *payload = buf + ASTS_HDR_LEN;
    return 0;
}

int asts_level_guard(uint32_t trace_id, uint8_t level) {
    if (level > 7) return -1;
    int free_slot = -1;
    for (int i = 0; i < ASTS_FLOWS; i++) {
        if (flows[i].used && flows[i].trace_id == trace_id) {
            if (level < flows[i].level) return -2;
            flows[i].level = level;
            return 0;
        }
        if (!flows[i].used && free_slot < 0) free_slot = i;
    }
    if (free_slot < 0) return -3;
    flows[free_slot].used = 1;
    flows[free_slot].trace_id = trace_id;
    flows[free_slot].level = level;
    return 1;
}

int asts_suite_select(uint8_t cpu_load, uint32_t rtt_ms, uint8_t loss_pct) {
    if (cpu_load > 85 || loss_pct > 5) return AST_SUITE_AES128_GCM;
    if (rtt_ms < 20) return AST_SUITE_AES256_GCM;
    return AST_SUITE_CHACHA20_POLY;
}

const char *asts_suite_name(int suite) {
    if (suite == AST_SUITE_AES256_GCM) return "AES-256-GCM";
    if (suite == AST_SUITE_CHACHA20_POLY) return "CHACHA20-POLY1305";
    if (suite == AST_SUITE_AES128_GCM) return "AES-128-GCM";
    return "UNKNOWN";
}

void ast_init(void) {
    for (int i = 0; i < ASTS_FLOWS; i++) {
        flows[i].used = 0;
        flows[i].trace_id = 0;
        flows[i].level = 0;
    }

    uint8_t payload[16];
    for (int i = 0; i < 16; i++) payload[i] = (uint8_t)(0xA0 + i);

    struct asts_frame tx;
    tx.version = ASTS_VERSION;
    tx.s_flag = 1;
    tx.level = 2;
    tx.r_flag = 3;
    tx.trace_id = 0x11223344u;
    tx.payload_len = 16;

    uint8_t buf[64];
    int n = asts_encode(buf, (int)sizeof(buf), &tx, payload);
    if (n != ASTS_HDR_LEN + 16) { serial_write("ASTS: codec failed\r\n"); return; }

    struct asts_frame rx;
    const uint8_t *pl = 0;
    if (asts_decode(buf, n, &rx, &pl) != 0 ||
        rx.version != tx.version || rx.s_flag != tx.s_flag ||
        rx.level != tx.level || rx.r_flag != tx.r_flag ||
        rx.trace_id != tx.trace_id || rx.payload_len != tx.payload_len) {
        serial_write("ASTS: decode mismatch\r\n");
        return;
    }
    for (int i = 0; i < 16; i++) {
        if (pl[i] != payload[i]) { serial_write("ASTS: payload mismatch\r\n"); return; }
    }
    serial_write("ASTS: codec ok\r\n");

    int g1 = asts_level_guard(0x11223344u, 2);
    int g2 = asts_level_guard(0x11223344u, 3);
    int g3 = asts_level_guard(0x11223344u, 1);
    if (g1 == 1 && g2 == 0 && g3 == -2)
        serial_write("ASTS: level guard ok\r\n");
    else {
        serial_write("ASTS: level guard failed ");
        serial_print_hex((uint64_t)((g1 << 8) | (g2 & 0xFF)));
        serial_print_hex((uint64_t)(g3 & 0xFFFFFFFF));
        serial_write("\r\n");
        return;
    }

    int s1 = asts_suite_select(10, 5, 0);
    int s2 = asts_suite_select(95, 5, 0);
    int s3 = asts_suite_select(20, 60, 0);
    if (s1 == AST_SUITE_AES256_GCM && s2 == AST_SUITE_AES128_GCM && s3 == AST_SUITE_CHACHA20_POLY)
        serial_write("ASTS: suite select ok\r\n");
    else {
        serial_write("ASTS: suite select failed\r\n");
        return;
    }

    last_suite = asts_suite_select(10, 8, 0);
    asts_ok = 1;
}

int ast_ready(void) { return asts_ok; }
int ast_last_suite(void) { return last_suite; }
