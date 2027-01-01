/* One file API over two filesystems: internal flash (littlefs) and
 * "sd:" paths on the microSD card (FAT via FatFs).
 * The filesystem lock is held from vfs_open() to vfs_close(). */
#ifndef VFS_H
#define VFS_H
#include <stdbool.h>
#include <stdint.h>
#include "ff.h"
#include "lfs.h"

enum { VFS_READ, VFS_WRITE, VFS_APPEND };

typedef struct {
    bool sd;
    union { lfs_file_t lfs; FIL fat; } u;
    struct lfs_file_config cfg;
    uint8_t cache[256];
} vfile_t;

typedef void (*vfs_list_cb)(const char *name, uint32_t size, bool dir);

bool vfs_init(bool *formatted);        /* mounts flash, formatting if blank */
int  vfs_open(vfile_t *f, const char *path, int mode);      /* 0 or error */
int  vfs_read(vfile_t *f, void *buf, int len);              /* bytes or <0 */
int  vfs_write(vfile_t *f, const void *buf, int len);       /* 0 or error */
uint32_t vfs_size(vfile_t *f);
int  vfs_close(vfile_t *f);

int  vfs_read_all(const char *path, char *buf, int max);    /* bytes or <0 */
int  vfs_write_all(const char *path, const void *data, int len, bool append);
int  vfs_remove(const char *path);
int  vfs_mkdir(const char *path);
int  vfs_list(const char *path, vfs_list_cb cb);
int  vfs_usage(bool sd, uint32_t *used_kb, uint32_t *total_kb);
int  vfs_format(void);                 /* flash only */

#endif
