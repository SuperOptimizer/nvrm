/* tests/t_cpu.c: nvrm's CPU-side checks, no GPU or driver needed (make test).
   - the GPU address layout: each process its own random bases (two processes timesliced on one GPU must not have
     different code at one address), every region's allocations aligned, apart from the others', the low region (QMDs,
     constant banks: 32-bit QMD pointers, address >> 8) under 1 TB, all below the shared and local windows;
     NVRM_VARAND=0 the fixed layout */
#include "../nvrm.c"
#include <stdio.h>
#include <sys/wait.h>

static int bad;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__), printf(__VA_ARGS__), printf("\n"), bad = 1; } } while (0)

/* a child's layout: the first address of each region, after a few allocations of each */
static void layout(u64 out[3])
{
    int fd[2];
    if (pipe(fd)) { perror("pipe"); exit(2); }
    pid_t p = fork();
    if (!p) { /* (a new process image: a fork would keep this one's layout) */
        char a[16];
        snprintf(a, sizeof a, "%d", fd[1]);
        execl("/proc/self/exe", "t_cpu", "layout", a, (char *)0);
        _exit(1);
    }
    close(fd[1]);
    if (read(fd[0], out, 3 * sizeof *out) != (ssize_t)(3 * sizeof *out)) { printf("FAIL: no layout from the child\n"); exit(1); }
    close(fd[0]);
    waitpid(p, 0, 0);
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "layout")) {
        u64 v[3];
        for (int r = 0; r < 3; r++) v[r] = va_take(0, 4096, 4096, r);
        return write(atoi(argv[2]), v, sizeof v) != (ssize_t)sizeof v;
    }
    /* this process: aligned, increasing, in range */
    u64 last[3] = {0};
    for (int i = 0; i < 200; i++)
        for (int r = 0; r < 3; r++) {
            const u64 al = (u64)4096 << (i % 10), sz = (u64)(i * 7919 % 64 + 1) << 20;
            u64 v = va_take(0, sz, al, r);
            CHECK(!(v & (al - 1)), "region %d: 0x%llx not aligned to 0x%llx", r, v, al);
            CHECK(v >= last[r], "region %d goes back: 0x%llx after 0x%llx", r, v, last[r]);
            last[r] = v + sz;
        }
    CHECK(last[VA_LOW] < (1ull << 40), "low region past 1 TB: 0x%llx (QMD pointers are 32-bit >> 8)", last[VA_LOW]);
    CHECK(last[VA_LOW] <= 0x20000000000ull, "low reaches code: 0x%llx", last[VA_LOW]);
    CHECK(last[VA_CODE] <= 0x140000000000ull, "code reaches high: 0x%llx", last[VA_CODE]);
    CHECK(last[VA_HIGH] < 0x729300000000ull, "high reaches the shared / local windows: 0x%llx", last[VA_HIGH]);
    /* processes: different bases (random 2 MB steps), unless NVRM_VARAND=0 */
    u64 a[3], b[3], c[3];
    unsetenv("NVRM_VARAND");
    layout(a), layout(b);
    for (int r = 0; r < 3; r++) CHECK(a[r] != b[r], "region %d at the same base in two processes: 0x%llx", r, a[r]);
    setenv("NVRM_VARAND", "0", 1);
    layout(b), layout(c);
    for (int r = 0; r < 3; r++) CHECK(b[r] == c[r], "NVRM_VARAND=0: region %d differs 0x%llx 0x%llx", r, b[r], c[r]);
    CHECK(b[VA_LOW] == 0x1000000000ull && b[VA_CODE] == 0x20000000000ull && b[VA_HIGH] == 0x140000000000ull,
          "NVRM_VARAND=0: not the fixed layout");
    printf("%s t_cpu: address layout\n", bad ? "FAIL" : "ok");
    return bad;
}
