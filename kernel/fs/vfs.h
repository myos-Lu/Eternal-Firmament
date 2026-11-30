#ifndef VFS_H
#define VFS_H

#include "efk.h"
#include "efs.h"

#define VFS_O_WRITE  1
#define VFS_O_CREATE 2
#define VFS_O_TRUNC  4

#define VFS_FD_MAX   8
#define VFS_MAX_TASK 4

int vfs_init(void);

int vfs_open(task_t *t, const char *path, int flags, int *fd);
int vfs_close(task_t *t, int fd);
int vfs_read(task_t *t, int fd, void *buf, uint32_t len, uint32_t *done);
int vfs_write(task_t *t, int fd, const void *buf, uint32_t len);
int vfs_lseek(task_t *t, int fd, long off, int whence);
int vfs_readdir(task_t *t, int fd, struct efs_dirent *out, int max);
int vfs_stat_path(task_t *t, const char *path, struct efs_stat *st);
int vfs_mkdir(task_t *t, const char *path);
int vfs_unlink(task_t *t, const char *path);
int vfs_rename(task_t *t, const char *oldp, const char *newp);
int vfs_rmdir(task_t *t, const char *path);
int vfs_chdir(task_t *t, const char *path);
int vfs_getcwd(task_t *t, char *buf, int len);
int vfs_sync(void);

#endif
