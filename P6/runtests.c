/*
 * runtests.c -- Test runner.  GIVEN.
 *
 *   ./runtests            run all tests in tests/
 *   ./runtests T05        run only tests whose name starts with T05
 *   ./runtests -v T05     verbose: print every operation
 *
 * Each test directory contains a script.txt.  The test works on a copy of
 * the disk image (tests/out/<test>.img), so you can inspect it afterwards:
 *   ./fsutil tests/out/T09_write_append.img dump
 *
 * Every test runs in a child process: a crash or an infinite loop in your
 * code fails that test only.
 */
#include <dirent.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include "fs.h"

#define TESTDIR "tests"
#define TIMEOUT 5

static int verbose = 0;

static void *load(const char *path, long *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    *len = ftell(f);
    fseek(f, 0, SEEK_SET);
    void *buf = malloc(*len ? *len : 1);
    if (fread(buf, 1, *len, f) != (size_t)*len) { fclose(f); free(buf); return NULL; }
    fclose(f);
    return buf;
}

static int copy_file(const char *from, const char *to)
{
    long n;
    void *data = load(from, &n);
    if (!data) return -1;
    FILE *f = fopen(to, "wb");
    if (!f) { free(data); return -1; }
    fwrite(data, 1, n, f);
    fclose(f);
    free(data);
    return 0;
}

static int compare_bytes(const char *what, const uint8_t *exp, const uint8_t *got,
                         uint32_t n, uint32_t base)
{
    for (uint32_t i = 0; i < n; i++)
        if (exp[i] != got[i]) {
            printf("      %s: first difference at file offset %u: expected 0x%02x, got 0x%02x\n",
                   what, base + i, exp[i], got[i]);
            uint32_t k = 0;
            for (uint32_t j = i; j < n; j++) k += exp[j] != got[j];
            printf("      (%u of %u bytes differ)\n", k, n);
            return 0;
        }
    return 1;
}

/* ------------------------------------------------ image diagnostics */

static const uint8_t *B(const uint8_t *img, uint32_t b) { return img + (size_t)b * BLOCK_SIZE; }

static const struct inode *I(const uint8_t *img, const struct superblock *s, uint32_t i)
{
    return (const struct inode *)(B(img, s->inode_start + i / INODES_PER_BLOCK)
                                  + (i % INODES_PER_BLOCK) * INODE_SIZE);
}

/* Who uses block b in image img?  Writes a description into out. */
static void owner(const uint8_t *img, const struct superblock *s, uint32_t b, char *out)
{
    for (uint32_t i = 1; i < s->ninodes; i++) {
        const struct inode *ino = I(img, s, i);
        if (ino->type == T_FREE) continue;
        for (int k = 0; k < NDIRECT; k++)
            if (ino->direct[k] == b) { sprintf(out, "file block %d of inode %u", k, i); return; }
        if (ino->indirect == b) { sprintf(out, "THE INDIRECT BLOCK of inode %u", i); return; }
        if (ino->indirect) {
            const uint32_t *p = (const uint32_t *)B(img, ino->indirect);
            for (uint32_t k = 0; k < NINDIRECT; k++)
                if (p[k] == b) { sprintf(out, "file block %u of inode %u (via indirect)", k + NDIRECT, i); return; }
        }
    }
    strcpy(out, "a free block");
}

static void explain_image_diff(const uint8_t *exp, const uint8_t *got, const struct superblock *s)
{
    int shown = 0;
    if (memcmp(exp, got, BLOCK_SIZE)) { printf("      superblock (block 0) was modified!\n"); shown++; }

    /* bitmaps */
    const struct { const char *name, *what; uint32_t blk, n; } maps[2] = {
        { "inode bitmap", "inode", s->ibitmap_start, s->ninodes },
        { "data bitmap",  "block", s->dbitmap_start, s->nblocks } };
    for (int m = 0; m < 2; m++) {
        const uint8_t *be = B(exp, maps[m].blk), *bg = B(got, maps[m].blk);
        int before = shown;
        for (uint32_t b = 0; b < maps[m].n && shown < 12; b++) {
            int e = (be[b / 8] >> (b % 8)) & 1, g = (bg[b / 8] >> (b % 8)) & 1;
            if (e != g) {
                printf("      %s: %s %u should be %s but is %s\n", maps[m].name, maps[m].what, b,
                       e ? "USED" : "FREE", g ? "USED" : "FREE");
                shown++;
            }
        }
        if (memcmp(be, bg, BLOCK_SIZE) && shown == before)
            { printf("      %s: bits beyond the end were modified\n", maps[m].name); shown++; }
    }

    /* inodes */
    for (uint32_t i = 0; i < s->ninodes && shown < 12; i++) {
        const struct inode *e = I(exp, s, i), *g = I(got, s, i);
        if (!memcmp(e, g, sizeof *e)) continue;
        printf("      inode %u differs:\n", i);
        if (e->type != g->type)   printf("        type     expected %u, got %u\n", e->type, g->type);
        if (e->nlink != g->nlink) printf("        nlink    expected %u, got %u\n", e->nlink, g->nlink);
        if (e->size != g->size)   printf("        size     expected %u, got %u\n", e->size, g->size);
        for (int k = 0; k < NDIRECT; k++)
            if (e->direct[k] != g->direct[k])
                printf("        direct[%d] expected %u, got %u\n", k, e->direct[k], g->direct[k]);
        if (e->indirect != g->indirect)
            printf("        indirect expected %u, got %u\n", e->indirect, g->indirect);
        if (e->pad != g->pad)     printf("        pad      expected %u, got %u\n", e->pad, g->pad);
        shown++;
    }

    /* data blocks */
    for (uint32_t b = s->data_start; b < s->nblocks && shown < 12; b++) {
        const uint8_t *de = B(exp, b), *dg = B(got, b);
        if (!memcmp(de, dg, BLOCK_SIZE)) continue;
        uint32_t k = 0, first = 0;
        for (uint32_t j = BLOCK_SIZE; j-- > 0;) if (de[j] != dg[j]) { k++; first = j; }
        char who[128];
        owner(exp, s, b, who);
        printf("      data block %u (%s) differs: %u bytes, first at byte %u "
               "(expected 0x%02x, got 0x%02x)\n", b, who, k, first, de[first], dg[first]);
        shown++;
    }
    if (shown >= 12) printf("      ... (more differences not shown)\n");
}

/* ---------------------------------------------------------- one test */

#define FAIL(...) do { printf("    FAIL line %d: ", lineno); printf(__VA_ARGS__); printf("\n"); \
                       printf("      > %s", line); fails++; } while (0)

static int run_test(const char *name)
{
    char path[1024], line[512], work[512], disk[256] = "", tdir[300];
    snprintf(tdir, sizeof tdir, TESTDIR "/%s", name);
    snprintf(path, sizeof path, "%s/script.txt", tdir);
    snprintf(work, sizeof work, TESTDIR "/out/%s.img", name);
    FILE *f = fopen(path, "r");
    if (!f) { printf("    cannot open %s\n", path); return 1; }

    int fails = 0, lineno = 0, mounted = 0;
    while (fgets(line, sizeof line, f)) {
        lineno++;
        char cmd[32], s1[256], s2[256];
        unsigned a, b, c;
        int exp;
        if (line[0] == '#' || line[0] == '\n') continue;
        if (verbose) printf("      %s", line);
        if (sscanf(line, "%31s", cmd) != 1) continue;

        if (!strcmp(cmd, "disk")) {
            sscanf(line, "disk %255s", disk);
            snprintf(path, sizeof path, TESTDIR "/%s", disk);
            if (copy_file(path, work) < 0 || fs_mount(work) < 0) { FAIL("cannot set up %s", path); break; }
            mounted = 1;
        } else if (!strcmp(cmd, "open")) {
            sscanf(line, "open %255s %d", s1, &exp);
            int r = fs_open(s1);
            if (r != exp) FAIL("fs_open(\"%s\") returned %d, expected %d", s1, r, exp);
        } else if (!strcmp(cmd, "bmap")) {
            sscanf(line, "bmap %u %u %d", &a, &b, &exp);
            struct inode ino;
            inode_read(a, &ino);
            uint32_t r = get_data_block(&ino, b);
            if (r != (uint32_t)exp)
                FAIL("get_data_block(inode %u, %u) returned %u, expected %d", a, b, r, exp);
        } else if (!strcmp(cmd, "create")) {
            sscanf(line, "create %255s %d", s1, &exp);
            int r = fs_create(s1);
            if (r != exp) FAIL("fs_create(\"%s\") returned %d, expected %d", s1, r, exp);
        } else if (!strcmp(cmd, "read")) {
            sscanf(line, "read %u %u %u %d %255s", &a, &b, &c, &exp, s1);
            uint8_t *buf = malloc(c + 64);
            memset(buf, 0x5A, c + 64);                  /* canary */
            int r = fs_read(a, b, buf, c);
            if (r != exp) FAIL("fs_read(%u, off=%u, len=%u) returned %d, expected %d", a, b, c, r, exp);
            else if (r > 0) {
                long n;
                snprintf(path, sizeof path, "%s/%s", tdir, s1);
                uint8_t *want = load(path, &n);
                if (!compare_bytes("data", want, buf, (uint32_t)n, b))
                    FAIL("fs_read(%u, off=%u, len=%u) returned wrong bytes (see %s)", a, b, c, path);
                free(want);
            }
            for (int k = 0; k < 64; k++)
                if (buf[c + k] != 0x5A) { FAIL("fs_read wrote past the end of the buffer!"); break; }
            free(buf);
        } else if (!strcmp(cmd, "write")) {
            sscanf(line, "write %u %u %255s %d", &a, &b, s2, &exp);
            long n;
            snprintf(path, sizeof path, "%s/%s", tdir, s2);
            uint8_t *data = load(path, &n);
            int r = fs_write(a, b, data, (uint32_t)n);
            if (r != exp) FAIL("fs_write(%u, off=%u, len=%ld) returned %d, expected %d", a, b, n, r, exp);
            free(data);
        } else if (!strcmp(cmd, "image")) {
            sscanf(line, "image %255s", s1);
            fs_unmount();
            mounted = 0;
            if (!strcmp(s1, "unchanged")) snprintf(path, sizeof path, TESTDIR "/%s", disk);
            else snprintf(path, sizeof path, "%s/%s", tdir, s1);
            long ne, ng;
            uint8_t *e = load(path, &ne), *g = load(work, &ng);
            if (!e || !g || ne != ng) FAIL("cannot compare images");
            else {
                /* The contents of a FREE data block do not matter (e.g. a
                 * contents of a free block have no meaning): ignore
                 * them.  The data bitmap itself is still compared.        */
                const struct superblock *s = (const struct superblock *)e;
                const uint8_t *bm = B(e, s->dbitmap_start);
                for (uint32_t b = s->data_start; b < s->nblocks && (long)(b + 1) * BLOCK_SIZE <= ng; b++)
                    if (!((bm[b / 8] >> (b % 8)) & 1))
                        memcpy(g + (size_t)b * BLOCK_SIZE, e + (size_t)b * BLOCK_SIZE, BLOCK_SIZE);
            }
            if (e && g && ne == ng && memcmp(e, g, ne)) {
                FAIL("the disk image is not as expected%s",
                     strcmp(s1, "unchanged") ? "" : " (it should NOT have been modified)");
                explain_image_diff(e, g, (const struct superblock *)e);
                printf("      inspect it with:  ./fsutil %s dump\n", work);
            }
            free(e); free(g);
        } else {
            FAIL("unknown command");
        }
    }
    if (mounted) fs_unmount();
    fclose(f);
    return fails;
}

static int cmpstr(const void *a, const void *b) { return strcmp(*(char **)a, *(char **)b); }

int main(int argc, char **argv)
{
    const char *filter = "";
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-v")) verbose = 1;
        else filter = argv[i];
    }
    setvbuf(stdout, NULL, _IONBF, 0);
    mkdir(TESTDIR "/out", 0755);

    DIR *d = opendir(TESTDIR);
    if (!d) { perror(TESTDIR); return 1; }
    char *names[256];
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < 256)
        if (e->d_name[0] == 'T' && !strncmp(e->d_name, filter, strlen(filter)))
            names[n++] = strdup(e->d_name);
    closedir(d);
    qsort(names, n, sizeof *names, cmpstr);

    int passed = 0;
    for (int i = 0; i < n; i++) {
        FILE *log = tmpfile();               /* child output, shown after the verdict */
        pid_t pid = fork();
        if (pid == 0) {
            dup2(fileno(log), STDOUT_FILENO);
            dup2(fileno(log), STDERR_FILENO);
            alarm(TIMEOUT);
            exit(run_test(names[i]) ? 1 : 0);
        }
        int st;
        waitpid(pid, &st, 0);
        printf("%-32s ", names[i]);
        if (WIFEXITED(st) && WEXITSTATUS(st) == 0) { printf("PASS\n"); passed++; }
        else if (WIFSIGNALED(st))
            printf("FAIL (crashed: %s)\n",
                   WTERMSIG(st) == SIGALRM ? "timeout, infinite loop?" : strsignal(WTERMSIG(st)));
        else if (WIFEXITED(st) && WEXITSTATUS(st) == 2) printf("FAIL (disk error)\n");
        else printf("FAIL\n");
        char buf[1024];
        size_t r;
        rewind(log);
        while ((r = fread(buf, 1, sizeof buf, log)) > 0) fwrite(buf, 1, r, stdout);
        fclose(log);
    }
    printf("\n%d / %d tests passed\n", passed, n);
    return passed == n ? 0 : 1;
}
