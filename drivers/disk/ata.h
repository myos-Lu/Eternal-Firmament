#ifndef ATA_H
#define ATA_H

#include "efk.h"

#define ATA_BLOCK_SIZE 4096

int ata_init(void);
int ata_ram_enable(uint32_t blocks);
int ata_is_ram(void);
int ata_count(void);
void ata_select(int idx);
int ata_read_block(uint32_t block, void *buf);
int ata_write_block(uint32_t block, const void *buf);
int ata_flush(void);
void blk_stats(uint64_t *reads, uint64_t *writes, uint64_t *rbytes, uint64_t *wbytes);

#endif
