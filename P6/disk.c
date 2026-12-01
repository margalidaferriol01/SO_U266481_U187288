/*
 * disk.c -- Emulated disk: a regular file accessed one block at a time.
 * GIVEN.  Do not modify.
 *
 * The disk image is a regular file, but the rest of the file system must
 * see it only as a disk: disk_read_block / disk_write_block are a surrogate
 * of the disk driver, the ONLY functions that touch the image file.
 */
#include <stdio.h>
#include <stdlib.h>
#include "fs.h"

static FILE *disk = NULL;
static uint32_t disk_nblocks = 0;

int disk_open(const char *path)
{
    disk = fopen(path, "r+b");
    if (!disk) { perror(path); return -1; }
    fseek(disk, 0, SEEK_END);
    long sz = ftell(disk);
    if (sz <= 0 || sz % BLOCK_SIZE != 0) {
        fprintf(stderr, "%s: size %ld is not a multiple of %d\n", path, sz, BLOCK_SIZE);
        fclose(disk); disk = NULL;
        return -1;
    }
    disk_nblocks = (uint32_t)(sz / BLOCK_SIZE);
    return 0;
}

void disk_close(void)
{
    if (disk) fclose(disk);
    disk = NULL;
}

static void check(uint32_t blockno)
{
    if (!disk) { fprintf(stderr, "disk: not open\n"); exit(2); }
    if (blockno >= disk_nblocks) {
        fprintf(stderr, "disk: block %u (0x%08x) out of range (disk has %u blocks)\n",
                blockno, blockno, disk_nblocks);
        if (blockno == 0xEEEEEEEEu)
            fprintf(stderr, "      0xEEEEEEEE is the garbage stored in free blocks: "
                            "did you use a block that was never zeroed (block_alloc)?\n");
        exit(2);
    }
}

void disk_read_block(uint32_t blockno, void *buf)
{
    check(blockno);
    fseek(disk, (long)blockno * BLOCK_SIZE, SEEK_SET);
    if (fread(buf, BLOCK_SIZE, 1, disk) != 1) { perror("disk_read_block"); exit(2); }
}

void disk_write_block(uint32_t blockno, const void *buf)
{
    check(blockno);
    if (blockno == 0) {
        fprintf(stderr, "disk: refusing to overwrite block 0 (superblock). "
                        "Did you use block number 0 as a data block?\n");
        exit(2);
    }
    fseek(disk, (long)blockno * BLOCK_SIZE, SEEK_SET);
    if (fwrite(buf, BLOCK_SIZE, 1, disk) != 1) { perror("disk_write_block"); exit(2); }
    fflush(disk);
}
