#include <string.h>
#include "console.h"
#include "kernel.h"
#include "shell.h"
#include "vfs.h"

static void list_entry(const char *name, uint32_t size, bool dir) {
    if (dir) kprintf("     <dir>  %s/\n", name);
    else kprintf("%10lu  %s\n", (unsigned long)size, name);
}

static void cmd_ls(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : "";
    int err = vfs_list(path, list_entry);
    if (err) shell_error("ls", err);
}

/* Streams src to the console (dst == NULL) or into dst. */
static void copy(const char *src, const char *dst) {
    static vfile_t in, out;              /* protected by the filesystem lock */
    static uint8_t buf[256];
    static kmutex_t lock;
    kmutex_lock(&lock);
    int err = vfs_open(&in, src, VFS_READ);
    if (err) { shell_error(src, err); goto done; }
    uint32_t left = vfs_size(&in);       /* fixed up front: safe with >> */
    if (dst && (err = vfs_open(&out, dst, VFS_WRITE))) {
        shell_error(dst, err);
        vfs_close(&in);
        goto done;
    }
    while (left && !shell_stop()) {
        int n = vfs_read(&in, buf, left < sizeof buf ? left : sizeof buf);
        if (n <= 0) { if (n < 0) shell_error(src, n); break; }
        left -= n;
        if (!dst) con_write((char *)buf, n);
        else if ((err = vfs_write(&out, buf, n))) { shell_error(dst, err); break; }
    }
    if (dst && (err = vfs_close(&out))) shell_error(dst, err);
    vfs_close(&in);
done:
    kmutex_unlock(&lock);
}

static void cmd_cat(int argc, char **argv) {
    if (argc != 2) { kprintf("usage: cat <file>\n"); return; }
    copy(argv[1], NULL);
}

static void cmd_cp(int argc, char **argv) {
    if (argc != 3) { kprintf("usage: cp <from> <to>\n"); return; }
    if (!strcmp(argv[1], argv[2])) { kprintf("cp: same file\n"); return; }
    copy(argv[1], argv[2]);
}

static void cmd_write(int argc, char **argv) {
    static char text[SCRIPT_MAX];
    bool append = argc == 3 && !strcmp(argv[1], "-a");
    if (argc != 2 && !append) { kprintf("usage: write [-a] <file>\n"); return; }
    if (!shell_interactive()) { kprintf("write: only from the prompt\n"); return; }
    const char *path = argv[argc - 1];
    int len = 0;
    kprintf("Type the text. A line with just . saves, Ctrl-C cancels.\n");
    for (;;) {
        char line[LINE_MAX_LEN];
        int n = shell_read_line(line, sizeof line, false);
        if (n < 0) { kprintf("cancelled\n"); return; }
        if (!strcmp(line, ".")) break;
        if (len + n + 1 > (int)sizeof text) { kprintf("write: over %d bytes, not saved\n", SCRIPT_MAX); return; }
        memcpy(text + len, line, n);
        len += n;
        text[len++] = '\n';
    }
    int err = vfs_write_all(path, text, len, append);
    if (err) shell_error(path, err);
    else kprintf("saved %d bytes to %s\n", len, path);
}

static void cmd_rm(int argc, char **argv) {
    if (argc != 2) { kprintf("usage: rm <file>\n"); return; }
    int err = vfs_remove(argv[1]);
    if (err) shell_error(argv[1], err);
}

static void cmd_mkdir(int argc, char **argv) {
    if (argc != 2) { kprintf("usage: mkdir <dir>\n"); return; }
    int err = vfs_mkdir(argv[1]);
    if (err) shell_error(argv[1], err);
}

static void cmd_df(int argc, char **argv) {
    bool sd = argc > 1 && !strncmp(argv[1], "sd", 2);
    uint32_t used, total;
    int err = vfs_usage(sd, &used, &total);
    if (err) shell_error("df", err);
    else kprintf("%s: %lu KB used of %lu KB\n", sd ? "sd" : "flash",
                 (unsigned long)used, (unsigned long)total);
}

static void cmd_format(int argc, char **argv) {
    if (!shell_interactive()) { kprintf("format: only from the prompt\n"); return; }
    char line[8];
    kprintf("Erase ALL files in internal flash? Type yes: ");
    if (shell_read_line(line, sizeof line, false) < 0 || strcmp(line, "yes")) {
        kprintf("cancelled\n");
        return;
    }
    int err = vfs_format();
    if (err) shell_error("format", err);
    else kprintf("done\n");
}

const command_t fs_commands[] = {
    { "ls",     cmd_ls,     "ls [dir|sd:]",     "list files" },
    { "cat",    cmd_cat,    "cat <file>",       "show a file" },
    { "write",  cmd_write,  "write [-a] <file>","type a file in (-a appends)" },
    { "cp",     cmd_cp,     "cp <from> <to>",   "copy, e.g. cp log.txt sd:log.txt" },
    { "rm",     cmd_rm,     "rm <file>",        "delete" },
    { "mkdir",  cmd_mkdir,  "mkdir <dir>",      "make a folder" },
    { "df",     cmd_df,     "df [sd:]",         "space used" },
    { "format", cmd_format, "format",           "erase internal storage" },
    { 0 }
};
