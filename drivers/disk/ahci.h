#ifndef AHCI_H
#define AHCI_H

#include "efk.h"

int ahci_init(void);
int ahci_ports(void);
void ahci_stats(uint64_t *reads, uint64_t *writes, uint64_t *rbytes, uint64_t *wbytes);
int ahci_sig(int port);
int ahci_read_sector(int port, uint32_t lba, uint8_t *out);
int ahci_read_block(uint32_t block, void *buf);
int ahci_write_block(uint32_t block, const void *buf);
int ahci_rw_block(int port, uint32_t block, void *buf, int write);

#endif
