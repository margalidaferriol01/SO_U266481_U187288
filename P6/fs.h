/*
 * fs.h -- A tiny Unix-like file system stored inside a regular file.
 *
 * On-disk layout (one block = 4096 bytes):
 *
 *   block 0          : superblock
 *   block 1          : inode bitmap   (bit i == 1  <=>  inode i is in use)
 *   block 2          : data bitmap    (bit b == 1  <=>  block b is in use)
 *   block 3          : inode table    (64 inodes of 64 bytes each)
 *   block 4 .. N-1   : data blocks
 *
 * Inodes 0 and 1 are reserved (0 means "no inode").  Inode 2 is the root
 * directory, as in ext2.  Every directory starts with "." and "..".
 * Block number 0 inside an inode means "no block allocated".
 *
 * DO NOT MODIFY THIS FILE.
 */
#ifndef FS_H
#define FS_H

#include <stdint.h>

#define BLOCK_SIZE      4096
#define FS_MAGIC        0x53465331u          /* "1SFS" */

#define NDIRECT         12                    /* direct pointers per inode    */
#define NINDIRECT       (BLOCK_SIZE / sizeof(uint32_t))   /* 1024 pointers  */
#define MAX_FILE_BLOCKS (NDIRECT + NINDIRECT)             /* 1036 blocks    */
#define MAX_FILE_SIZE   ((uint32_t)MAX_FILE_BLOCKS * BLOCK_SIZE)

#define INODE_SIZE      64
#define INODES_PER_BLOCK (BLOCK_SIZE / INODE_SIZE)        /* 64             */

#define T_FREE  0                             /* inode not in use             */
#define T_FILE  1                             /* regular file                 */
#define T_DIR   2                             /* directory                    */

#define ROOT_INUM 2                           /* as in ext2                   */

#define NAME_LEN 28                           /* includes the final '\0'      */

struct superblock {
    uint32_t magic;          /* FS_MAGIC                                   */
    uint32_t nblocks;        /* total number of blocks in the disk         */
    uint32_t ninodes;        /* total number of inodes                     */
    uint32_t ibitmap_start;  /* first block of the inode bitmap            */
    uint32_t dbitmap_start;  /* first block of the data (block) bitmap     */
    uint32_t inode_start;    /* first block of the inode table             */
    uint32_t data_start;     /* first data block                           */
};

struct inode {
    uint16_t type;               /* T_FREE, T_FILE or T_DIR                */
    uint16_t nlink;              /* number of directory entries to it      */
    uint32_t size;               /* file size in bytes                     */
    uint32_t direct[NDIRECT];    /* block numbers of file blocks 0..11     */
    uint32_t indirect;           /* block holding NINDIRECT block numbers  */
    uint32_t pad;                /* unused, makes the struct 64 bytes      */
};

struct fs_dirent {
    uint32_t inum;               /* 0 = free slot                          */
    char     name[NAME_LEN];     /* '\0'-terminated                        */
};

/* The superblock of the mounted disk (filled by fs_mount). */
extern struct superblock sb;

/* ------------------------------------------------------------------ */
/* disk.c  (GIVEN)  -- the "hardware": read/write whole blocks         */
/* ------------------------------------------------------------------ */
int  disk_open(const char *path);   /* 0 on success, -1 on error */
void disk_close(void);
void disk_read_block(uint32_t blockno, void *buf);        /* buf: BLOCK_SIZE */
void disk_write_block(uint32_t blockno, const void *buf); /* buf: BLOCK_SIZE */

/* ------------------------------------------------------------------ */
/* fs_given.c  (GIVEN)                                                  */
/* ------------------------------------------------------------------ */
int  fs_mount(const char *path);    /* disk_open + read & check superblock */
void fs_unmount(void);
void inode_read(uint32_t inum, struct inode *ino);
void inode_write(uint32_t inum, const struct inode *ino);
int  ibitmap_get(uint32_t inum);                /* inode bitmap: 1 = used */
void ibitmap_set(uint32_t inum, int value);     /* writes the bitmap back */
int  dbitmap_get(uint32_t blockno);             /* data bitmap:  1 = used */
void dbitmap_set(uint32_t blockno, int value);  /* writes the bitmap back */
/* Look for `name` in directory `dir_inum`.  Returns its inode number or -1.
 * (Only scans the direct blocks of the directory.) */
int  dir_lookup(uint32_t dir_inum, const char *name);

/* Allocate a free data block (lowest number first): mark it in the data
 * bitmap and fill it with zeros.  Returns its number, or 0 if the disk is
 * full.                                                                  */
uint32_t block_alloc(void);

/* Add the entry (inum, name) at the end of directory `dir_inum`.  Uses
 * inode_read and YOUR fs_write, so it works once fs_write works.
 * Returns 0, or -1 (not a directory, name too long, write failed).       */
int  dir_add_entry(uint32_t dir_inum, const char *name, uint32_t inum);
void fs_dump(void);                              /* debug print            */

/* ------------------------------------------------------------------ */
/* fs.c  (YOUR WORK)                                                    */
/* ------------------------------------------------------------------ */
/* Disk block that holds file block n of `ino`, or 0 if not allocated.   */
uint32_t get_data_block(const struct inode *ino, uint32_t n);

/* Read up to len bytes starting at byte off.  Returns bytes read, or -1. */
int fs_read(uint32_t inum, uint32_t off, void *buf, uint32_t len);

/* Like get_data_block, but allocates missing blocks (and the indirect
 * block) on demand.  May modify *ino: the caller must write it back.
 * Returns the block number, or 0 on error.                               */
uint32_t get_or_alloc_data_block(struct inode *ino, uint32_t n);

/* Write len bytes at byte off.  Returns bytes written, or -1.            */
int fs_write(uint32_t inum, uint32_t off, const void *buf, uint32_t len);

/* Create an empty regular file in the root directory: take the lowest
 * free inode in the inode bitmap, mark it, initialise the inode and add a
 * directory entry (dir_add_entry).  Returns its inode number, or -1.      */
int fs_create(const char *name);

/* Returns the inode number of `path`, or -1.
 * Given version: only files directly in the root ("name" or "/name").
 * Step 6 (Part 4): full paths such as "/docs/notes.txt".                 */
int fs_open(const char *path);

#endif
