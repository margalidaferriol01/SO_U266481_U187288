/*
 * fs.c -- YOUR WORK GOES HERE.  This is the only file you modify.
 *
 * Implement the functions in order (Step 1 .. Step 6).  Each step lists
 * what to do, some hints, and the typical mistakes ("WATCH OUT").
 * After each step, run its tests:   make test   or   make T05
 *
 * THE DISK IS EMULATED BY A FILE (the disk image), but you must treat it
 * as a real disk.  disk_read_block / disk_write_block are a surrogate of
 * the disk driver and the ONLY way to access it: you are NOT allowed to use
 * open, read, write, lseek, fopen, fread, fwrite, fseek... on the image.
 * Every access to the disk goes through disk_read_block / disk_write_block,
 * directly or through the other given functions.
 *
 * Useful things you already have (see fs.h):
 *   sb                         the superblock (sb.nblocks, sb.data_start ...)
 *   disk_read_block(b, buf)    read  disk block b into buf (BLOCK_SIZE bytes)
 *   disk_write_block(b, buf)   write buf into disk block b
 *   inode_read(i, &ino)        load inode i (a COPY in memory)
 *   inode_write(i, &ino)       store inode i back to disk
 *   ibitmap_get(i) / ibitmap_set(i, v)    inode bitmap
 *   dbitmap_get(b) / dbitmap_set(b, v)    data bitmap
 *   dir_lookup(dir, name)      inode number of name inside directory dir
 *   block_alloc()              allocate the lowest free data block (zeroed)
 *   dir_add_entry(dir, name, i) add the entry (i, name) to directory dir
 */
#include <stdio.h>
#include <string.h>
#include "fs.h"

/* ====================================================================
 * PART 1 -- READING FILES
 * ==================================================================== */

/* ====================================================================
 * Step 1.  get_data_block                     tests: T01 (used by T02-T05)
 *
 * Return the disk block number that stores file block n of the inode
 * (file block n holds bytes n*BLOCK_SIZE .. (n+1)*BLOCK_SIZE-1), or 0 if
 * it is not allocated.  This function must NOT modify anything.
 *
 *  1. If n < NDIRECT: the answer is ino->direct[n].
 *  2. Otherwise subtract NDIRECT.  If the result is >= NINDIRECT, return 0
 *     (too big).
 *  3. If ino->indirect == 0, return 0 (no indirect block yet).
 *  4. Otherwise read the block ino->indirect into an array
 *        uint32_t ptr[NINDIRECT];
 *     and return the right entry.
 *
 * WATCH OUT:
 *  - Forgetting to subtract NDIRECT gives a block number that LOOKS valid.
 *    T01 checks big.bin (inode 5) file blocks 12, 13 and 14.
 *  - The blocks of a file are NOT contiguous: never compute direct[0] + n.
 *    Compare your answers with ./fsutil tests/base.img dump
 * ==================================================================== */
uint32_t get_data_block(const struct inode *ino, uint32_t n)
{
    // Si és un bloc directe, el número ja és dins l'inode.
    if (n < NDIRECT)
        return ino->direct[n];

    // Els blocs indirectes comencen just després dels directes.
    n -= NDIRECT;
    if (n >= NINDIRECT || ino->indirect == 0)
        return 0;

    // Llegim la taula indirecta i miram quin bloc toca.
    uint32_t ptr[NINDIRECT];
    disk_read_block(ino->indirect, ptr);
    return ptr[n];
}

/* ====================================================================
 * Step 2.  fs_read                                tests: T02 T03 T04 T05
 *
 * Copy up to len bytes of file inum, starting at byte off, into buf, and
 * return the number of bytes copied.
 *
 *  1. Check inum (0 < inum < sb.ninodes) and load the inode.  Return -1 if
 *     it is invalid or its type is T_FREE.
 *  2. Never read past the end of the file: if off >= size return 0; if
 *     off + len > size, reduce len.
 *  3. Loop, ONE BLOCK PER ITERATION, until len bytes are copied:
 *
 *        uint32_t done = 0;
 *        while (done < len) {
 *            uint32_t pos   = off + done;          // byte of the file
 *            uint32_t n     = pos / BLOCK_SIZE;    // which file block
 *            uint32_t boff  = pos % BLOCK_SIZE;    // where inside the block
 *            uint32_t chunk = min(BLOCK_SIZE - boff, len - done);
 *            // read file block n (get_data_block + disk_read_block) and
 *            // copy chunk bytes from  block + boff  to  buf + done
 *            done += chunk;
 *        }
 *
 *  4. Return the number of bytes copied (done).
 *
 * HINTS:
 *  - Only the first iteration can have boff != 0, and only the last one can
 *    have chunk < BLOCK_SIZE - boff.  The formula handles both cases: do not
 *    write special cases.
 *  - If get_data_block returns 0 the block is a "hole" (never written):
 *    copy zeros.
 *  - Use (uint8_t *)buf to do arithmetic on buf: you cannot add to a
 *    void * in standard C.
 *
 * WATCH OUT:
 *  - Reading past the end of the file, or past the end of buf (the tests
 *    put a canary after the buffer).
 *  - chunk == 0 makes the loop infinite (the test then fails by timeout).
 *
 * When T02 passes:  ./fsutil tests/base.img cat small.txt  works.
 * ==================================================================== */
int fs_read(uint32_t inum, uint32_t off, void *buf, uint32_t len)
{
    // comprovam que l'inode existeixi i que no sigui lliure
    if (inum == 0 || inum >= sb.ninodes)
        return -1;

    struct inode ino;
    inode_read(inum, &ino);
    if (ino.type == T_FREE)
        return -1;

    // no llegim més enllà del final del fitxer 
    if (off >= ino.size)
        return 0;
    if (len > ino.size - off)
        len = ino.size - off;

    uint32_t done = 0;
    uint8_t block[BLOCK_SIZE];
    while (done < len) {
        // calculam quin bloc hem de llegir i quina part mos interessa 
        uint32_t pos = off + done;
        uint32_t n = pos / BLOCK_SIZE;
        uint32_t boff = pos % BLOCK_SIZE;
        uint32_t chunk = BLOCK_SIZE - boff;
        if (chunk > len - done)
            chunk = len - done;

        uint32_t b = get_data_block(&ino, n);
        if (b == 0) {
            // si el bloc no està assignat, el llegim com si fossin zeros
            memset((uint8_t *)buf + done, 0, chunk);
        } 
        else {
            // copiam només el tros que toca del bloc al buffer de sortida
            disk_read_block(b, block);
            memcpy((uint8_t *)buf + done, block + boff, chunk);
        }
        done += chunk;
    }

    return (int)done;
}

/* ====================================================================
 * PART 2 -- WRITING FILES
 * ==================================================================== */

/* ====================================================================
 * Step 3.  get_or_alloc_data_block                tests: (used by T09-T13)
 *
 * Same as get_data_block, but when a block is missing, allocate it with
 * the given block_alloc() and record it.  Return the block number, or 0 if
 * n is too big or the disk is full (block_alloc returns 0).
 *
 * block_alloc (in fs_given.c) takes the LOWEST free block of the data
 * bitmap, marks it as used and fills it with zeros.  Always use it: free
 * blocks contain garbage (0xEE...), and a new indirect block must start
 * with all its 1024 pointers at 0.
 *
 *  - direct (n < NDIRECT): if ino->direct[n] == 0, allocate a block and
 *    store it in ino->direct[n].  This only changes the COPY in memory:
 *    the caller (fs_write) will call inode_write.
 *  - indirect:
 *      1. if ino->indirect == 0, FIRST allocate the indirect block itself
 *         and store it in ino->indirect;
 *      2. read the indirect block; if entry (n - NDIRECT) is 0, allocate the
 *         data block and store its number in the array;
 *      3. WRITE THE INDIRECT BLOCK BACK TO DISK.
 *
 * WATCH OUT:
 *  - Allocate in this order (indirect block first, then the data block):
 *    the tests expect it.
 *  - Forgetting step 3: the new pointer is lost (T11, T12).
 * ==================================================================== */
uint32_t get_or_alloc_data_block(struct inode *ino, uint32_t n)
{
    if (n < NDIRECT) {
        // si encara no hi ha bloc directe, n'agafam un de lliure
        if (ino->direct[n] == 0)
            ino->direct[n] = block_alloc();
        return ino->direct[n];
    }

    // miram si el bloc demanat es pot guardar dins la taula indirecta
    n -= NDIRECT;
    if (n >= NINDIRECT)
        return 0;

    // si encara no tenim taula indirecta, l'hem de crear primer
    if (ino->indirect == 0) {
        ino->indirect = block_alloc();
        if (ino->indirect == 0)
            return 0;
    }

    uint32_t ptr[NINDIRECT];
    disk_read_block(ino->indirect, ptr);
    if (ptr[n] == 0) {
        // reservam el bloc de dades i deixam apuntada la seva posició
        ptr[n] = block_alloc();
        if (ptr[n] == 0)
            return 0;
        // guardam els canvis de la taula indirecta al disc
        disk_write_block(ino->indirect, ptr);
    }
    return ptr[n];
}

/* ====================================================================
 * Step 4.  fs_write                     tests: T06 T07 T08 T09 T10 T11 T12
 *
 * Write len bytes from buf into file inum, starting at byte off, and return
 * the number of bytes written.
 *
 *  1. Check inum and load the inode (-1 if invalid or T_FREE).  Return 0 if
 *     len == 0, and -1 if off + len > MAX_FILE_SIZE.
 *  2. Same loop as fs_read, but get each block with get_or_alloc_data_block
 *     (stop the loop if it returns 0: disk full).
 *  3. READ-MODIFY-WRITE: if chunk < BLOCK_SIZE, read the block first, copy
 *     your bytes into it, then write the whole block back.  (If chunk ==
 *     BLOCK_SIZE you may skip the read.)
 *  4. After the loop: if off + done > size, set the new size.  Then
 *     inode_write (the size and maybe the block pointers changed).
 *  5. Return done (or -1 if nothing could be written).
 *
 * Writing past the end of the file is allowed: the bytes between the old
 * end and off are left uninitialised (unspecified content).  Only allocate
 * the blocks you actually write into; the blocks in between stay as holes.
 *
 * WATCH OUT:
 *  - Writing a partial block without reading it first destroys the rest
 *    of the block (T07).
 *  - Changing only the in-memory inode: everything looks fine until the
 *    file is reopened (T09).
 *  - Setting size = off + len always: overwriting the middle of a file must
 *    not shrink it (T07, T08).
 * ==================================================================== */
int fs_write(uint32_t inum, uint32_t off, const void *buf, uint32_t len)
{
    // comprovam que l'inode sigui vàlid i que la mida no passi del màxim
    if (inum == 0 || inum >= sb.ninodes)
        return -1;

    struct inode ino;
    inode_read(inum, &ino);
    if (ino.type == T_FREE)
        return -1;
    if (len == 0)
        return 0;
    if (off > MAX_FILE_SIZE || len > MAX_FILE_SIZE - off)
        return -1;

    uint32_t done = 0;
    uint8_t block[BLOCK_SIZE];
    while (done < len) {
        // calculam el bloc i el tros que hem d'escriure en aquesta volta
        uint32_t pos = off + done;
        uint32_t n = pos / BLOCK_SIZE;
        uint32_t boff = pos % BLOCK_SIZE;
        uint32_t chunk = BLOCK_SIZE - boff;
        if (chunk > len - done)
            chunk = len - done;

        uint32_t b = get_or_alloc_data_block(&ino, n);
        if (b == 0)
            break;

        // si no omplim tot el bloc, primer el llegim per no llevar dades
        if (chunk < BLOCK_SIZE)
            disk_read_block(b, block);
        memcpy(block + boff, (const uint8_t *)buf + done, chunk);
        disk_write_block(b, block);
        done += chunk;
    }

    // actualitzam la mida només si hem escrit més enllà de l'antiga mida
    if (off + done > ino.size)
        ino.size = off + done;
    // deixam guardats al disc la mida i els blocs nous de l'inode
    inode_write(inum, &ino);
    return done == 0 ? -1 : (int)done;
}

/* ====================================================================
 * PART 3 -- CREATING FILES
 * ==================================================================== */

/* ====================================================================
 * Step 5.  fs_create                                          tests: T13
 *
 * Create an empty regular file called `name` in the root directory and
 * return its inode number (the "creating a new file" operation of T11).
 *
 *  1. Return -1 if name is empty, has a '/', is too long
 *     (strlen(name) >= NAME_LEN), or already exists (dir_lookup).
 *  2. Search for a free inode: the LOWEST i with ibitmap_get(i) == 0.
 *     Return -1 if there is none.
 *  3. Mark the inode bitmap as used: ibitmap_set(i, 1).
 *  4. Update the inode: all zeros (memset), type = T_FILE, nlink = 1, and
 *     write it to disk with inode_write.
 *  5. Add the entry (i, name) to the root directory with the given
 *        dir_add_entry(ROOT_INUM, name, i)
 *     (it appends the entry with YOUR fs_write, so fs_write must work).
 *     If it fails, return -1.
 *  6. Return i.
 *
 * WATCH OUT:
 *  - Forgetting ibitmap_set: the next fs_create returns the same inode.
 *  - Forgetting inode_write: the inode is still free (T_FREE) on disk.
 *  - The order of the steps matters for the tests: they expect the lowest
 *    free inode.
 * ==================================================================== */
int fs_create(const char *name)
{
    // comprovem que el nom sigui valid
    if (strlen(name) == 0) {
        return -1;
    }
    if (strlen(name) >= NAME_LEN) {
        return -1;
    }
    for (int k = 0; name[k] != '\0'; k++) {
        if (name[k] == '/') {
            return -1;
        }
    }
    // si ja existeix un fitxer amb aquest nom, error
    if (dir_lookup(ROOT_INUM, name) != -1) {
        return -1;
    }

    // busquem el primer inode lliure
    int lliure = -1;
    for (uint32_t i = 1; i < sb.ninodes; i++) {
        if (ibitmap_get(i) == 0) {
            lliure = i;
            break;
        }
    }
    if (lliure == -1) {
        return -1;
    }

    // el marquem com a ocupat al bitmap
    ibitmap_set(lliure, 1);

    // preparem l'inode nou i el guardem al disc
    struct inode nou;
    memset(&nou, 0, sizeof(nou));
    nou.type = T_FILE;
    nou.nlink = 1;
    inode_write(lliure, &nou);

    // afegim el nom al directori arrel
    if (dir_add_entry(ROOT_INUM, name, lliure) == -1) {
        return -1;
    }

    return lliure;
}

/* ====================================================================
 * PART 4 -- OPENING FILES BY PATH
 * ==================================================================== */

/* ====================================================================
 * Step 6.  fs_open                                            test: T14
 *
 * Return the inode number of `path`, or -1 if it does not exist.
 * The version below is GIVEN and only works for files in the root
 * directory ("small.txt" or "/small.txt").  Make it work with full paths
 * such as "/docs/sub/deep.txt" ("opening a file" in T11):
 *
 *  1. Start at the root: inum = ROOT_INUM.
 *  2. Split the path in components separated by '/'.  For each component,
 *     look it up in the current directory: inum = dir_lookup(inum, comp).
 *     If it is not found, return -1.
 *  3. When there are no more components, return inum.
 *
 * HINTS:
 *  - Copy each component into a char comp[NAME_LEN] buffer ('\0'-ended):
 *    dir_lookup needs a string.  strcspn(path, "/") gives its length.
 *  - "/" alone (no components) is the root itself.
 *  - "." and ".." are normal directory entries: "/docs/../small.txt"
 *    works with no extra code.
 *
 * WATCH OUT:
 *  - Multiple or trailing slashes ("//docs//notes.txt", "/docs/") must
 *    be ignored, not treated as empty names.
 *  - A component longer than NAME_LEN - 1 cannot exist: return -1
 *    (and do not overflow comp).
 *  - A regular file in the middle of a path ("/small.txt/x") is an error;
 *    dir_lookup already returns -1 if the inode is not a directory.
 * ==================================================================== */
int fs_open(const char *path)
{
    int inum = ROOT_INUM; // comencem a l'arrel
    char nom[NAME_LEN];
    int i = 0;

    while (path[i] != '\0') {
        // saltem les barres
        while (path[i] == '/') {
            i++;
        }
        // si ja hem arribat al final, parem
        if (path[i] == '\0') {
            break;
        }

        // copiem el nom fins a la seguent barra
        int j = 0;
        while (path[i] != '/' && path[i] != '\0') {
            if (j >= NAME_LEN - 1) {
                return -1; // nom massa llarg
            }
            nom[j] = path[i];
            j++;
            i++;
        }
        nom[j] = '\0';

        // busquem el nom dins del directori actual
        inum = dir_lookup(inum, nom);
        if (inum == -1) {
            return -1; // no existeix
        }
    }

    return inum;
}