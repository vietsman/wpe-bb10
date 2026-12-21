#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

int main(void)
{
    size_t page = (size_t)sysconf(_SC_PAGESIZE);
    void *p = mmap(0, page, PROT_READ | PROT_WRITE | PROT_EXEC,
                   MAP_PRIVATE | MAP_ANON, -1, 0);
    if (p == MAP_FAILED) {
        printf("mmap RWX failed: %s\n", strerror(errno));
        return 1;
    }

    /* ARM mode: mov r0, #42; bx lr */
    uint32_t *code = (uint32_t *)p;
    code[0] = 0xe3a0002a;
    code[1] = 0xe12fff1e;

    if (msync(p, page, MS_INVALIDATE_ICACHE) != 0)
        printf("msync: %s\n", strerror(errno));

    int (*fn)(void) = (int (*)(void))p;
    int r = fn();
    printf("rwx=%p result=%d\n", p, r);

    if (mprotect(p, page, PROT_READ | PROT_EXEC) != 0)
        printf("mprotect RX: %s\n", strerror(errno));
    r = fn();
    printf("rx=%p result=%d\n", p, r);

    /* Thumb mode: movs r0, #42; bx lr; call with the Thumb bit set. */
    void *q = mmap(0, page, PROT_READ | PROT_WRITE | PROT_EXEC,
                   MAP_PRIVATE | MAP_ANON, -1, 0);
    if (q == MAP_FAILED) {
        printf("mmap RWX (thumb) failed: %s\n", strerror(errno));
        return 3;
    }
    uint16_t *tcode = (uint16_t *)q;
    tcode[0] = 0x202a;
    tcode[1] = 0x4770;
    msync(q, page, MS_INVALIDATE_ICACHE);
    int (*tfn)(void) = (int (*)(void))((uintptr_t)q | 1);
    int tr = tfn();
    printf("thumb=%p result=%d\n", q, tr);

    return (r == 42 && tr == 42) ? 0 : 2;
}
