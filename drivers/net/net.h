#ifndef NET_H
#define NET_H

#include "efk.h"

#define NET_IP(a,b,c,d) ((uint32_t)(a) | ((uint32_t)(b) << 8) | ((uint32_t)(c) << 16) | ((uint32_t)(d) << 24))

struct net_stat {
    uint64_t rx_packets, rx_bytes, tx_packets, tx_bytes;
};

int net_init(void);
void net_stats(struct net_stat *out);
int net_up(void);
void net_mac(uint8_t out[6]);
uint32_t net_ip(void);
uint32_t net_gateway(void);
int net_ping(uint32_t ip, uint64_t *cycles);
int net_ast_probe(uint32_t ip, uint8_t level, uint32_t trace, uint64_t *cycles);
int net_udp_send(uint32_t ip, uint16_t sport, uint16_t dport, const uint8_t *data, int len);
int net_udp_recv(uint16_t port, uint8_t *out, int max, int tries);
int net_dns_a(const char *name, uint32_t *out_ip);
int net_tcp_connect(uint32_t ip, uint16_t port);
int net_tcp_send(const uint8_t *data, int len);
int net_tcp_recv(uint8_t *out, int max, int tries);
int net_tcp_close(void);
int net_http_get(uint32_t ip, uint16_t port, const char *host, const char *path, char *out, int max, int *status);

#endif
