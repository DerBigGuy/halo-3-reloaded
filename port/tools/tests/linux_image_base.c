// Check the loader snapshot and formatter without installing a signal handler or causing a fault.
#include "../../sdk/runtime/crash_linux.c"
#include <assert.h>
#include <dlfcn.h>

static char message[2 * sizeof(unsigned long) + 3];

void PORT_MS_ABI port_write_error(const char *text)
{
    assert(strlen(text) < sizeof(message));
    memcpy(message, text, strlen(text) + 1);
}

int main(void)
{
    Dl_info loaded;
    assert(dladdr((void *)&main, &loaded));
    assert(dl_iterate_phdr(port_find_code, 0) == 1);
    assert(port_image_base == (unsigned long)loaded.dli_fbase);
    assert(port_code_begin <= (unsigned long)&main && (unsigned long)&main < port_code_end);
    port_write_hex(0x123456789abcdef0ul);
    assert(!strcmp(message, "0x123456789abcdef0"));
    port_write_hex(1);
    assert(!strcmp(message, "0x0000000000000001"));
    return 0;
}
