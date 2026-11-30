#ifndef AST_H
#define AST_H

#include "efk.h"

#define ASTS_HDR_LEN 12
#define ASTS_VERSION 1

#define ASTS_DATA             0x0
#define ASTS_POLICY_UPDATE    0x1
#define ASTS_AUDIT_SYNC       0x2
#define ASTS_SENSITIVE_CHECK  0x3
#define ASTS_SENSITIVE_ACK    0x4

#define AST_SUITE_AES256_GCM     1
#define AST_SUITE_CHACHA20_POLY  2
#define AST_SUITE_AES128_GCM     3

struct asts_frame {
    uint8_t  version;
    uint8_t  s_flag;
    uint8_t  level;
    uint8_t  r_flag;
    uint32_t trace_id;
    uint32_t payload_len;
};

int asts_encode(uint8_t *buf, int cap, struct asts_frame *f, const uint8_t *payload);
int asts_decode(const uint8_t *buf, int len, struct asts_frame *f, const uint8_t **payload);
int asts_level_guard(uint32_t trace_id, uint8_t level);
int asts_suite_select(uint8_t cpu_load, uint32_t rtt_ms, uint8_t loss_pct);
const char *asts_suite_name(int suite);
void ast_init(void);
int ast_ready(void);
int ast_last_suite(void);

#endif
