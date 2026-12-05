#ifndef EFS_H
#define EFS_H

#include "efk.h"

#define EFS_BLOCK_SIZE   4096
#define EFS_MAGIC        0x45464653
#define EFS_VERSION      1
#define EFS_INODE_SIZE   128
#define EFS_NAME_MAX     24
#define EFS_ROOT_INO     1
#define EFS_MAX_DEPTH    16

#define EFS_MODE_FREE    0
#define EFS_MODE_FILE    1
#define EFS_MODE_DIR     2

struct efs_super {
    uint32_t magic;
    uint32_t version;
    uint32_t block_size;
    uint32_t total_blocks;
    uint32_t inode_count;
    uint32_t inode_size;
    uint32_t inode_table;
    uint32_t inode_bitmap;
    uint32_t block_bitmap;
    uint32_t first_data;
    uint32_t root_inode;
    uint32_t free_blocks;
    uint32_t free_inodes;
    uint32_t mount_count;
    uint32_t dirty;
    uint64_t last_mount_tick;
    uint32_t checksum;
    uint8_t  pad[EFS_BLOCK_SIZE - 64];
};

struct efs_volume_stat {
    uint32_t mounted;
    uint32_t total_blocks, free_blocks, block_size;
    uint32_t inodes, free_inodes, mount_count, dirty;
};

void efs_stats(struct efs_volume_stat *out);

struct efs_inode {
    uint16_t mode;
    uint16_t nlink;
    uint32_t size;
    uint32_t blocks;
    uint32_t atime;
    uint32_t mtime;
    uint32_t direct[12];
    uint32_t indirect;
    uint32_t dindirect;
    uint32_t reserved[13];
};

struct efs_dirent {
    uint32_t inode;
    uint8_t  type;
    uint8_t  name_len;
    uint8_t  pad[2];
    char     name[EFS_NAME_MAX];
};

struct efs_fsinfo {
    uint32_t total_blocks;
    uint32_t free_blocks;
    uint32_t inode_count;
    uint32_t free_inodes;
};

struct efs_stat {
    uint32_t inode;
    uint32_t size;
    uint32_t blocks;
    uint32_t mtime;
    uint32_t type;
    uint32_t nlink;
};

int efs_init(void);
int efs_format(void);
int efs_sync(void);
int efs_fsinfo(struct efs_fsinfo *out);
int efs_checked_ro(void);

uint32_t efs_root_ino(void);
int efs_ino_read(uint32_t ino, struct efs_inode *out);
int efs_ino_write(uint32_t ino, const struct efs_inode *in);

int efs_lookup(uint32_t dir, const char *name, uint32_t *out, uint8_t *type);
int efs_create(uint32_t dir, const char *name, uint8_t type, uint32_t *out);
int efs_remove(uint32_t dir, const char *name);
int efs_rename(uint32_t sdir, const char *sname, uint32_t ddir, const char *dname);
int efs_rmdir(uint32_t dir, const char *name);

int efs_read(uint32_t ino, uint32_t off, void *buf, uint32_t len, uint32_t *done);
int efs_write(uint32_t ino, uint32_t off, const void *buf, uint32_t len);

#endif
