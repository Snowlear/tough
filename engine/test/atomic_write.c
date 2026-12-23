/* Run once in a fresh output directory. No rendering, no application data. */
#include "tough.h"
#ifdef TOUGH_ATOMIC_WRITE
static int contents(const char *path, const char *expected) {
    usize size = 0;
    char *p = plat_read_file(path, &size);
    if (!p) return 0;
    int ok = size == str_len(expected);
    for (usize i = 0; ok && i < size; i++) ok = p[i] == expected[i];
    plat_free(p, size + 1);
    return ok;
}
#endif
int tough_main(void) {
#ifdef TOUGH_ATOMIC_WRITE
    const char *path = plat_beside_exe("atomic-write-test.dat");
    if (!plat_write_file_atomic(path, "first", 5, 0)) return 1;
    if (plat_write_file_atomic(path, "second", 6, 0) || !contents(path, "first")) return 2;
    if (!plat_write_file_atomic(path, "new", 3, 1) || !contents(path, "new")) return 3;
    return 0;
#else
    return 77;
#endif
}
