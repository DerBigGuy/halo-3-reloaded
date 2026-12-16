#pragma once

#include <stdio.h>

// Keep the last failed run across successful restarts, without copying a
// potentially very large trace or replacing the prior snapshot on read error.
static int h3_copy_failure_tail(FILE *source, FILE *dest)
{
    char buf[4096];
    if (!source || !dest || fseek(source, 0, SEEK_END)) return 0;
    long end = ftell(source);
    if (end <= 0 || fseek(source, end > 262144 ? end - 262144 : 0, SEEK_SET)) return 0;
    long left = end > 262144 ? 262144 : end;
    while (left) {
        size_t n = left > (long)sizeof(buf) ? sizeof(buf) : (size_t)left;
        if (fread(buf, 1, n, source) != n || fwrite(buf, 1, n, dest) != n) return 0;
        left -= (long)n;
    }
    return fflush(dest) == 0;
}
