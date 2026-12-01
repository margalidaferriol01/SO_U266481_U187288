/*
 * fs_given.c -- Helper functions you can use.  GIVEN.  Do not modify.
 */
#include <stdio.h>
#include <string.h>
#include "fs.h"

struct superblock sb;

int fs_mount(const char *path)
{
    uint8_t buf[BLOCK_SIZE];
    if (disk_open(path) < 0) return -1;
    disk_read_block(0, buf);
    memcpy(&sb, buf, sizeof sb);
    if (sb.magic != FS_MAGIC) {
        fprintf(stderr, "%s: bad magic number, not a file system image\n", path);
        disk_close();
        return -1;
    }
    return 0;
}

void fs_unmount(void)
{
    disk_close();
}

/* ---------------------------- inodes ---------------------------- */

static void inode_check(uint32_t inum)
{
    if (inum == 0 || inum >= sb.ninodes) {
        fprintf(stderr, "inode number %u out of range\n", inum);
        /* not fatal: callers should check, but warn loudly */
    }
}

void inode_read(uint32_t inum, struct inode *ino)
{
    uint8_t buf[BLOCK_SIZE];
    inode_check(inum);
    uint32_t blk = sb.inode_start + inum / INODES_PER_BLOCK;
    disk_read_block(blk, buf);
    memcpy(ino, buf + (inum % INODES_PER_BLOCK) * INODE_SIZE, sizeof *ino);
}

void inode_write(uint32_t inum, const struct inode *ino)
{
    uint8_t buf[BLOCK_SIZE];
    inode_check(inum);
    uint32_t blk = sb.inode_start + inum / INODES_PER_BLOCK;
    disk_read_block(blk, buf);                 /* read-modify-write! */
    memcpy(buf + (inum % INODES_PER_BLOCK) * INODE_SIZE, ino, sizeof *ino);
    disk_write_block(blk, buf);
}

/* ---------------------------- bitmaps --------------------------- */
/* Bit n of a bitmap is bit (n % 8) of byte (n / 8) of the bitmap block. */

static int bit_get(uint32_t bitmap_block, uint32_t n)
{
    uint8_t buf[BLOCK_SIZE];
    disk_read_block(bitmap_block, buf);
    return (buf[n / 8] >> (n % 8)) & 1;
}

static void bit_set(uint32_t bitmap_block, uint32_t n, int value)
{
    uint8_t buf[BLOCK_SIZE];
    disk_read_block(bitmap_block, buf);            /* read-modify-write! */
    if (value) buf[n / 8] |=  (uint8_t)(1u << (n % 8));
    else       buf[n / 8] &= (uint8_t)~(1u << (n % 8));
    disk_write_block(bitmap_block, buf);
}

int  ibitmap_get(uint32_t inum)               { return bit_get(sb.ibitmap_start, inum); }
void ibitmap_set(uint32_t inum, int value)    { bit_set(sb.ibitmap_start, inum, value); }
int  dbitmap_get(uint32_t blockno)            { return bit_get(sb.dbitmap_start, blockno); }
void dbitmap_set(uint32_t blockno, int value) { bit_set(sb.dbitmap_start, blockno, value); }

/* -------------------------- directories -------------------------- */

int dir_lookup(uint32_t dir_inum, const char *name)
{
    struct inode dir;
    struct fs_dirent entries[BLOCK_SIZE / sizeof(struct fs_dirent)];
    inode_read(dir_inum, &dir);
    if (dir.type != T_DIR) return -1;

    uint32_t nentries = dir.size / sizeof(struct fs_dirent);
    uint32_t per_block = BLOCK_SIZE / sizeof(struct fs_dirent);
    for (uint32_t i = 0; i < nentries; i++) {
        if (i / per_block >= NDIRECT) break;          /* direct blocks only */
        if (i % per_block == 0) {
            uint32_t b = dir.direct[i / per_block];
            if (b == 0) return -1;
            disk_read_block(b, entries);
        }
        struct fs_dirent *de = &entries[i % per_block];
        if (de->inum != 0 && strncmp(de->name, name, NAME_LEN) == 0)
            return (int)de->inum;
    }
    return -1;
}

/* ------------------------- allocation ---------------------------- */

uint32_t block_alloc(void)
{
    uint8_t zero[BLOCK_SIZE];
    for (uint32_t b = sb.data_start; b < sb.nblocks; b++) {
        if (!dbitmap_get(b)) {                 /* lowest free block      */
            dbitmap_set(b, 1);                 /* mark it as used        */
            memset(zero, 0, BLOCK_SIZE);       /* free blocks contain    */
            disk_write_block(b, zero);         /* garbage: zero it       */
            return b;
        }
    }
    return 0;                                  /* disk full              */
}

/* ------------------------ directory entries ---------------------- */

int dir_add_entry(uint32_t dir_inum, const char *name, uint32_t inum)
{
    struct inode dir;
    struct fs_dirent de;

    inode_read(dir_inum, &dir);                /* the parent directory   */
    if (dir.type != T_DIR || strlen(name) >= NAME_LEN) return -1;

    memset(&de, 0, sizeof de);                 /* no garbage in the name */
    de.inum = inum;
    strncpy(de.name, name, NAME_LEN - 1);

    /* A directory is just a file: append the entry at its end. */
    if (fs_write(dir_inum, dir.size, &de, sizeof de) != (int)sizeof de)
        return -1;
    return 0;
}

/* ----------------------------- debug ----------------------------- */

void fs_dump(void)
{
    printf("superblock: nblocks=%u ninodes=%u ibitmap@%u dbitmap@%u inodes@%u data@%u\n",
           sb.nblocks, sb.ninodes, sb.ibitmap_start, sb.dbitmap_start,
           sb.inode_start, sb.data_start);
    printf("used inodes (inode bitmap):");
    for (uint32_t i = 0; i < sb.ninodes; i++)
        if (ibitmap_get(i)) printf(" %u", i);
    printf("\nused blocks (data bitmap):");
    for (uint32_t b = 0; b < sb.nblocks; b++)
        if (dbitmap_get(b)) printf(" %u", b);
    printf("\n");
    for (uint32_t i = 1; i < sb.ninodes; i++) {
        struct inode ino;
        inode_read(i, &ino);
        if (ino.type == T_FREE) continue;
        printf("inode %u: type=%s nlink=%u size=%u\n  direct:", i,
               ino.type == T_DIR ? "dir" : "file", ino.nlink, ino.size);
        for (int k = 0; k < NDIRECT; k++) printf(" %u", ino.direct[k]);
        printf("\n  indirect: %u", ino.indirect);
        if (ino.indirect) {
            uint32_t ptr[NINDIRECT];
            disk_read_block(ino.indirect, ptr);
            printf(" ->");
            for (uint32_t k = 0; k < NINDIRECT; k++)
                if (ptr[k]) printf(" [%u]=%u", k, ptr[k]);
        }
        printf("\n");
        if (ino.type == T_DIR && ino.direct[0]) {
            struct fs_dirent de[BLOCK_SIZE / sizeof(struct fs_dirent)];
            disk_read_block(ino.direct[0], de);
            for (uint32_t k = 0; k < ino.size / sizeof(struct fs_dirent) && k < BLOCK_SIZE / sizeof(struct fs_dirent); k++)
                if (de[k].inum) printf("    %-28s -> inode %u\n", de[k].name, de[k].inum);
        }
    }
}
