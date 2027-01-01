#include <string.h>
#include "pico/stdlib.h"
#include "hardware/flash.h"
#include "hardware/sync.h"
#include "board.h"
#include "kernel.h"
#include "sdcard.h"
#include "vfs.h"

#define FIRMWARE_RESERVE (1024u * 1024u)   /* first 1 MB belongs to the OS */

static kmutex_t lock;
static lfs_t lfs;
static struct lfs_config cfg;
static uint8_t read_buf[256], prog_buf[256], lookahead[32];
static uint32_t fs_base;
static FATFS fat;
static int sd_open_files;

/* ---- flash block device (core 1 is never started, so masking IRQs is enough) */
static int bd_read(const struct lfs_config *c, lfs_block_t block, lfs_off_t off,
                   void *buf, lfs_size_t size) {
    memcpy(buf, (const void *)(XIP_BASE + fs_base + block * c->block_size + off), size);
    return 0;
}

static int bd_prog(const struct lfs_config *c, lfs_block_t block, lfs_off_t off,
                   const void *buf, lfs_size_t size) {
    uint32_t s = save_and_disable_interrupts();
    flash_range_program(fs_base + block * c->block_size + off, buf, size);
    restore_interrupts(s);
    return 0;
}

static int bd_erase(const struct lfs_config *c, lfs_block_t block) {
    uint32_t s = save_and_disable_interrupts();
    flash_range_erase(fs_base + block * c->block_size, c->block_size);
    restore_interrupts(s);
    return 0;
}

static int bd_sync(const struct lfs_config *c) { return 0; }

bool vfs_init(bool *formatted) {
    fs_base = FIRMWARE_RESERVE;
    cfg = (struct lfs_config){
        .read = bd_read, .prog = bd_prog, .erase = bd_erase, .sync = bd_sync,
        .read_size = 16, .prog_size = FLASH_PAGE_SIZE, .block_size = FLASH_SECTOR_SIZE,
        .block_count = (board_flash_size() - FIRMWARE_RESERVE) / FLASH_SECTOR_SIZE,
        .block_cycles = 500, .cache_size = 256, .lookahead_size = sizeof lookahead,
        .read_buffer = read_buf, .prog_buffer = prog_buf, .lookahead_buffer = lookahead,
    };
    *formatted = false;
    if (lfs_mount(&lfs, &cfg) == 0) return true;
    *formatted = true;
    return lfs_format(&lfs, &cfg) == 0 && lfs_mount(&lfs, &cfg) == 0;
}

static bool is_sd(const char **path) {
    if (strncmp(*path, "sd:", 3)) return false;
    *path += 3;
    return true;
}

/* The card is re-initialised whenever it goes from idle to in use, so it can be
 * swapped between commands. */
static int sd_begin(void) {
    if (sd_open_files == 0) {
        sd_invalidate();
        FRESULT r = f_mount(&fat, "", 1);
        if (r != FR_OK) return -(int)r - 1000;
    }
    sd_open_files++;
    return 0;
}

static void sd_end(void) {
    if (--sd_open_files == 0) f_unmount("");
}

int vfs_open(vfile_t *f, const char *path, int mode) {
    kmutex_lock(&lock);
    f->sd = is_sd(&path);
    int err;
    if (f->sd) {
        err = sd_begin();
        if (!err) {
            BYTE m = mode == VFS_READ ? FA_READ
                   : mode == VFS_WRITE ? (FA_WRITE | FA_CREATE_ALWAYS)
                   : (FA_WRITE | FA_OPEN_APPEND);
            FRESULT r = f_open(&f->u.fat, path, m);
            if (r != FR_OK) { sd_end(); err = -(int)r - 1000; }
        }
    } else {
        int flags = mode == VFS_READ ? LFS_O_RDONLY
                  : mode == VFS_WRITE ? (LFS_O_WRONLY | LFS_O_CREAT | LFS_O_TRUNC)
                  : (LFS_O_WRONLY | LFS_O_CREAT | LFS_O_APPEND);
        f->cfg = (struct lfs_file_config){ .buffer = f->cache };
        err = lfs_file_opencfg(&lfs, &f->u.lfs, path, flags, &f->cfg);
    }
    if (err) kmutex_unlock(&lock);
    return err;
}

int vfs_read(vfile_t *f, void *buf, int len) {
    if (!f->sd) return lfs_file_read(&lfs, &f->u.lfs, buf, len);
    UINT n = 0;
    FRESULT r = f_read(&f->u.fat, buf, len, &n);
    return r == FR_OK ? (int)n : -(int)r - 1000;
}

int vfs_write(vfile_t *f, const void *buf, int len) {
    if (!f->sd) {
        lfs_ssize_t n = lfs_file_write(&lfs, &f->u.lfs, buf, len);
        return n == len ? 0 : (n < 0 ? (int)n : LFS_ERR_NOSPC);
    }
    UINT n = 0;
    FRESULT r = f_write(&f->u.fat, buf, len, &n);
    if (r != FR_OK) return -(int)r - 1000;
    return (int)n == len ? 0 : LFS_ERR_NOSPC;
}

uint32_t vfs_size(vfile_t *f) {
    return f->sd ? (uint32_t)f_size(&f->u.fat) : (uint32_t)lfs_file_size(&lfs, &f->u.lfs);
}

int vfs_close(vfile_t *f) {
    int err;
    if (f->sd) {
        FRESULT r = f_close(&f->u.fat);
        err = r == FR_OK ? 0 : -(int)r - 1000;
        sd_end();
    } else {
        err = lfs_file_close(&lfs, &f->u.lfs);
    }
    kmutex_unlock(&lock);
    return err;
}

int vfs_read_all(const char *path, char *buf, int max) {
    vfile_t f;
    int err = vfs_open(&f, path, VFS_READ);
    if (err) return err;
    int n = vfs_read(&f, buf, max);
    vfs_close(&f);
    return n;
}

int vfs_write_all(const char *path, const void *data, int len, bool append) {
    vfile_t f;
    int err = vfs_open(&f, path, append ? VFS_APPEND : VFS_WRITE);
    if (err) return err;
    if (len) err = vfs_write(&f, data, len);
    int e2 = vfs_close(&f);
    return err ? err : e2;
}

int vfs_remove(const char *path) {
    int err;
    kmutex_lock(&lock);
    if (is_sd(&path)) {
        err = sd_begin();
        if (!err) {
            FRESULT r = f_unlink(path);
            err = r == FR_OK ? 0 : -(int)r - 1000;
            sd_end();
        }
    } else {
        err = lfs_remove(&lfs, path);
    }
    kmutex_unlock(&lock);
    return err;
}

int vfs_mkdir(const char *path) {
    int err;
    kmutex_lock(&lock);
    if (is_sd(&path)) {
        err = sd_begin();
        if (!err) {
            FRESULT r = f_mkdir(path);
            err = r == FR_OK ? 0 : -(int)r - 1000;
            sd_end();
        }
    } else {
        err = lfs_mkdir(&lfs, path);
    }
    kmutex_unlock(&lock);
    return err;
}

int vfs_list(const char *path, vfs_list_cb cb) {
    int err = 0;
    kmutex_lock(&lock);
    if (is_sd(&path)) {
        err = sd_begin();
        if (!err) {
            DIR d;
            FILINFO info;
            FRESULT r = f_opendir(&d, path);
            if (r == FR_OK) {
                while ((r = f_readdir(&d, &info)) == FR_OK && info.fname[0])
                    cb(info.fname, (uint32_t)info.fsize, info.fattrib & AM_DIR);
                f_closedir(&d);
            }
            if (r != FR_OK) err = -(int)r - 1000;
            sd_end();
        }
    } else {
        lfs_dir_t d;
        struct lfs_info info;
        err = lfs_dir_open(&lfs, &d, *path ? path : "/");
        if (!err) {
            while (lfs_dir_read(&lfs, &d, &info) > 0)
                if (strcmp(info.name, ".") && strcmp(info.name, ".."))
                    cb(info.name, info.size, info.type == LFS_TYPE_DIR);
            lfs_dir_close(&lfs, &d);
        }
    }
    kmutex_unlock(&lock);
    return err;
}

int vfs_usage(bool sd, uint32_t *used_kb, uint32_t *total_kb) {
    int err = 0;
    kmutex_lock(&lock);
    if (sd) {
        err = sd_begin();
        if (!err) {
            DWORD free_clusters;
            FATFS *fs;
            FRESULT r = f_getfree("", &free_clusters, &fs);
            if (r == FR_OK) {
                *total_kb = (uint32_t)((uint64_t)(fs->n_fatent - 2) * fs->csize / 2);
                *used_kb = *total_kb - (uint32_t)((uint64_t)free_clusters * fs->csize / 2);
            } else {
                err = -(int)r - 1000;
            }
            sd_end();
        }
    } else {
        lfs_ssize_t blocks = lfs_fs_size(&lfs);
        if (blocks < 0) err = blocks;
        *used_kb = blocks * (cfg.block_size / 1024);
        *total_kb = cfg.block_count * (cfg.block_size / 1024);
    }
    kmutex_unlock(&lock);
    return err;
}

int vfs_format(void) {
    kmutex_lock(&lock);
    lfs_unmount(&lfs);
    int err = lfs_format(&lfs, &cfg);
    if (!err) err = lfs_mount(&lfs, &cfg);
    kmutex_unlock(&lock);
    return err;
}
