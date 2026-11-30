#ifndef NET_H
#define NET_H

#include "efk.h"

#define NET_IP(a,b,c,d) ((uint32_t)(a) | ((uint32_t)(b) << 8) | ((uint32_t)(c) << 16) | ((uint32_t)(d) << 24))

int net_init(void);
int net_up(void);
void net_mac(uint8_t out[6]);
uint32_t net_ip(void);
uint32_t net_gateway(void);
int net_ping(uint32_t ip, uint64_t *cycles);
int net_ast_probe(uint32_t ip, uint8_t level, uint32_t trace, uint64_t *cycles);

#endif
