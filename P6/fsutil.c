/*
 * fsutil.c -- Small command-line tool to play with a disk image using
 * YOUR functions.  GIVEN.
 *
 *   ./fsutil disk.img dump                 print superblock, bitmaps, inodes
 *   ./fsutil disk.img ls                   list the root directory
 *   ./fsutil disk.img cat PATH             print a file (uses fs_open + fs_read)
 *   ./fsutil disk.img hexdump PATH OFF LEN hexdump LEN bytes at OFF
 *   ./fsutil disk.img write PATH OFF       write stdin into PATH at OFF
 *   ./fsutil disk.img create NAME          create an empty file in /
 *   ./fsutil disk.img put NAME LOCALFILE   create NAME and copy LOCALFILE in
 *
 * Tip: work on a COPY of an image, e.g.  cp tests/base.img /tmp/d.img
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fs.h"

static int open_or_die(const char *path)
{
    int inum = fs_open(path);
    if (inum < 0) { fprintf(stderr, "%s: not found\n", path); exit(1); }
    return inum;
}

static void *slurp(FILE *f, uint32_t *len)
{
    size_t cap = 1 << 16, n = 0, r;
    char *buf = malloc(cap);
    while ((r = fread(buf + n, 1, cap - n, f)) > 0) {
        n += r;
        if (n == cap) buf = realloc(buf, cap *= 2);
    }
    *len = (uint32_t)n;
    return buf;
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: %s IMAGE dump|ls|cat|hexdump|write|create|put ...\n", argv[0]);
        return 1;
    }
    if (fs_mount(argv[1]) < 0) return 1;
    const char *cmd = argv[2];

    if (!strcmp(cmd, "dump")) {
        fs_dump();
    } else if (!strcmp(cmd, "ls")) {
        struct inode root;
        struct fs_dirent de;
        inode_read(ROOT_INUM, &root);
        for (uint32_t off = 0; off < root.size; off += sizeof de) {
            if (fs_read(ROOT_INUM, off, &de, sizeof de) != (int)sizeof de) break;
            if (de.inum == 0) continue;
            struct inode ino;
            inode_read(de.inum, &ino);
            printf("%-28s inode %-3u %s %u bytes\n", de.name, de.inum,
                   ino.type == T_DIR ? "dir " : "file", ino.size);
        }
    } else if (!strcmp(cmd, "cat") && argc == 4) {
        int inum = open_or_die(argv[3]);
        char buf[BLOCK_SIZE];
        uint32_t off = 0;
        int n;
        while ((n = fs_read(inum, off, buf, sizeof buf)) > 0) {
            fwrite(buf, 1, n, stdout);
            off += n;
        }
    } else if (!strcmp(cmd, "hexdump") && argc == 6) {
        int inum = open_or_die(argv[3]);
        uint32_t off = strtoul(argv[4], 0, 0), len = strtoul(argv[5], 0, 0);
        unsigned char *buf = malloc(len ? len : 1);
        int n = fs_read(inum, off, buf, len);
        printf("fs_read returned %d\n", n);
        for (int i = 0; i < n; i++) {
            if (i % 16 == 0) printf("%08x:", off + i);
            printf(" %02x", buf[i]);
            if (i % 16 == 15 || i == n - 1) printf("\n");
        }
        free(buf);
    } else if (!strcmp(cmd, "write") && argc == 5) {
        int inum = open_or_die(argv[3]);
        uint32_t len;
        void *data = slurp(stdin, &len);
        printf("fs_write returned %d\n", fs_write(inum, strtoul(argv[4], 0, 0), data, len));
        free(data);
    } else if (!strcmp(cmd, "create") && argc == 4) {
        printf("fs_create returned %d\n", fs_create(argv[3]));
    } else if (!strcmp(cmd, "put") && argc == 5) {
        FILE *f = fopen(argv[4], "rb");
        if (!f) { perror(argv[4]); return 1; }
        uint32_t len;
        void *data = slurp(f, &len);
        fclose(f);
        int inum = fs_create(argv[3]);
        printf("fs_create returned %d\n", inum);
        if (inum > 0) printf("fs_write returned %d\n", fs_write(inum, 0, data, len));
        free(data);
    } else {
        fprintf(stderr, "bad command\n");
        return 1;
    }
    fs_unmount();
    return 0;
}
