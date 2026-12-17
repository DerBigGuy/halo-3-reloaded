// Run through forge_maps.py. The only files this program sees are synthetic or
// user-supplied copies in a fresh, private data directory.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../sdk/kernel/content.h"
#include "../../sdk/kernel/storage.h"
#include "../../sdk/kernel/storage_host.h"
#include "../../sdk/kernel/forge_blf.h"
#include "../../../include/saved_games/forge_files.h"

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "Line %d: %s\n", __LINE__, #expr); exit(1); } } while (0)

// Only the game runtime is stubbed. Use the real filesystem, content and BLF implementations.
int PORT_MS_ABI port_config_modded_maps(void) { return 0; }
void PORT_MS_ABI port_write_error(const char *text) { fputs(text, stderr); }
#ifdef _WIN32
// COFF resolves these unrelated xex_crypt.c imports before discarding unused functions.
// Fail loudly if a catalogue test ever leaves the normal SHA-1 path.
const void *port_map_swap_before_hash(const void *data, unsigned long size, void *scratch)
{
    (void)data; (void)size; (void)scratch; abort();
}
int port_map_swap_after_verify(int verified) { (void)verified; abort(); }
int port_host_random(void *data, unsigned long size) { (void)data; (void)size; abort(); }
#else
void PORT_MS_ABI Sleep(unsigned int ms) { (void)ms; abort(); }
void *PORT_MS_ABI GetProcessHeap(void) { return NULL; }
#endif
void *PORT_MS_ABI RtlAllocateHeap(void *heap, unsigned int flags, size_t size)
{
    (void)heap; (void)flags;
    return malloc(size);
}
int PORT_MS_ABI RtlFreeHeap(void *heap, unsigned int flags, void *memory)
{
    (void)heap; (void)flags;
    free(memory);
    return 1;
}
static unsigned char raw[PORT_FORGE_MAX_SIZE], scratch[PORT_FORGE_MAX_SIZE];
static unsigned char native[PORT_FORGE_NATIVE_SIZE], copy[PORT_FORGE_NATIVE_SIZE];
static unsigned char metadata[PORT_FORGE_METADATA_SIZE];
static const unsigned int title = 0x4d5307e6;
static const unsigned long long owner = 0x1000000000000001ull;

static void check_fixture(const unsigned char *file)
{
    const unsigned char *m = file + 0x40, *v = file + 0x148, *o = v + 0x130 + 0x54;
    CHECK(!memcmp(m, "\xef\xcd\xab\x90\x78\x56\x34\x12", 8));
    CHECK(!memcmp(m + 8, "T\0\xe9\0s\0t\0 \0\x30\x57\xf3\x56", 14));
    CHECK(!memcmp(m + 0xa8, "Test author", 11));
    CHECK(!memcmp(m + 0xc0, "\x88\x77\x66\x55\x44\x33\x22\x11", 8));
    CHECK(!memcmp(v + 0xf8, "\x0c\0\x01\0\x02\0\x01\0\x9a\x01\0\0", 12));
    CHECK(!memcmp(v + 0x12c, "\x20\xa7\xad\x23", 4));
    CHECK(!memcmp(o, "\x03\0\xfe\xff", 4));
    CHECK(!memcmp(o + 0x10, "\0\0\xa0\x3f", 4));
    CHECK(!memcmp(o + 0x34, "\x44\x33\x22\x11\x34\x12\x03\x04\x23\x01", 10));
    CHECK(!memcmp(o + 0x3e, "\x03\x08\x01\x19\x05\x03\0\0\xc0\x3f", 10));
    CHECK(!memcmp(v + 0xd34c, "\x11\x02\0\xe2\x01\x0a\x01\x19\0\0\x2a\x42", 12));
    CHECK(!memcmp(v + 0xdf50, "\x01\0\0\xe9", 4));
}

static void check_codec(unsigned int size, int fixture)
{
    CHECK(!port_forge_blf_decode(raw, 0xe1e8));
    CHECK(!port_forge_blf_decode(raw, 0xf001));
    CHECK(!port_forge_metadata(raw, 0x147, metadata));
    CHECK(port_forge_metadata(raw, 0x240, metadata));
    memcpy(scratch, raw, size);
    CHECK(port_forge_blf_decode(scratch, size));
    CHECK(!memcmp(metadata, scratch + 0x40, sizeof(metadata)));
    if (fixture)
        check_fixture(scratch);
    CHECK(port_forge_blf_encode(scratch, size));
    CHECK(!memcmp(scratch, raw, size));
    scratch[PORT_FORGE_FILE_SIZE] = 1;
    CHECK(!port_forge_blf_decode(scratch, PORT_FORGE_FILE_SIZE + 1));

    const unsigned int bad[] = { 0, 4, 8, 12, 0x30, 0x34, 0x38, 0x40 + 0xb8,
        0x138, 0x13c, 0x140, 0x148 + 0xf8, 0x148 + 0xfa, 0x148 + 0xfc, 0x148 + 0xfe,
        0x148 + 0x100, 0xe1d8, 0xe1dc, 0xe1e0, 0xe1e4, 0xe1e8 };
    for (unsigned int i = 0; i < sizeof(bad) / sizeof(*bad); ++i) {
        memcpy(scratch, raw, size);
        scratch[bad[i]] ^= 0x80;
        CHECK(!port_forge_blf_decode(scratch, size));
    }
    if (fixture) {
        const unsigned int object = 0x148 + 0x130 + 0x54;
        const unsigned int malformed[] = { object + 12, object + 0x43, 0x148 + 0xd330 };
        for (unsigned int i = 0; i < sizeof(malformed) / sizeof(*malformed); ++i) {
            memcpy(scratch, raw, size);
            scratch[malformed[i]] = 4;
            CHECK(!port_forge_blf_decode(scratch, size));
        }
        memcpy(scratch, raw, size);
        memset(scratch + object + 0x10, 0xff, 4);
        CHECK(!port_forge_blf_decode(scratch, size));
    }
}

static void list_imports(int delete_first)
{
    port_content_package items[32];
    unsigned int n, total, disposition;
    // Unrelated catalogue queries must not consume this profile's import pass.
    CHECK(!port_content_list(owner, 0x4d530877, 1, 0, items, 32, &n, &total) && !n);
    CHECK(!port_content_list(0, title, 1, 0, items, 32, &n, &total) && !n);
    CHECK(!port_content_list(owner, title, 1, 0, items, 32, &n, &total) && n == total);
    int deleted = 0;
    for (unsigned int i = 0; i < n; ++i) {
        const port_content_package *item = &items[i];
        CHECK(item->owner == owner && item->title_id == title && item->content_type == 1);
        printf("%.*s\n", PORT_CONTENT_FILE_NAME, item->file_name);
        if (!strncmp(item->file_name, "usermap00000000516EEEF91", PORT_CONTENT_FILE_NAME)) {
            CHECK(!port_content_open("Imported", item, 3, &disposition));
            CHECK(port_forge_read("Imported:\\sandbox.map", native, sizeof(native)));
            CHECK(!port_content_close("Imported"));
        }
        if (delete_first && !strncmp(item->file_name, "slayer11", PORT_CONTENT_FILE_NAME)) {
            CHECK(!port_content_delete(item));
            ++deleted;
        }
    }
    CHECK(deleted == delete_first);
}

int main(int argc, char **argv)
{
    CHECK(argc == 3 && getenv("HALO3_DATA") && !strcmp(getenv("HALO3_DATA"), argv[1]));
    CHECK(port_host_directory_exists(argv[1]));
    if (!strcmp(argv[2], "imports") || !strcmp(argv[2], "imports-delete")) {
        list_imports(!strcmp(argv[2], "imports-delete"));
        return 0;
    }
    const char *src = "Source:\\sandbox.map", *dst = "Save:\\sandbox.map";
    unsigned int n, total, disposition, size;
    port_content_package items[4];
    CHECK(!port_content_list(owner, title, 1, 0, items, 4, &n, &total) && n == 1 && total == 1);
    port_content_package imported = items[0];
    CHECK(!strncmp(imported.file_name, "usermap-d", 9));
    CHECK(!port_content_list(owner, 0x4d530877, 1, 0, items, 4, &n, &total) && !n);
    CHECK(!port_content_list(0, title, 1, 0, items, 4, &n, &total) && !n);
    CHECK(!port_content_open("Source", &imported, 3, &disposition) && disposition == 2);
    char path[PORT_STORAGE_PATH];
    CHECK(!port_storage_path("Source:\\other.blf", PORT_STORAGE_READ, path, NULL));
    CHECK(!port_storage_path("Source:\\..\\sandbox.map", PORT_STORAGE_WRITE, path, NULL));
    CHECK(port_storage_path("source:/Sandbox.MAP", PORT_STORAGE_READ, path, NULL));
    CHECK(!port_host_read_file(path, raw, sizeof(raw), &size));
    check_codec(size, !strcmp(argv[2], "fixture"));
    CHECK(!memcmp(imported.display_name, metadata + 8, 32));
    CHECK(port_forge_read(src, native, sizeof(native)));
    CHECK(!memcmp(native, "flb_", 4) && !memcmp(native + 0x138, "vpam", 4));
    CHECK(!memcmp(native + 0x148 + 0xdf4c, "\xff\xff\xff\xff", 4));
    CHECK(!port_forge_read(src, copy, sizeof(copy) - 1));
    CHECK(port_content_delete(&imported) != 0);

    port_content_package saved = imported;
    strcpy(saved.file_name, "usermap00000000516EEEF91");
    CHECK(!port_content_open("Save", &saved, 1, &disposition) && disposition == 1);
    CHECK(port_content_open("Again", &saved, 1, &disposition) != 0);
    memcpy(copy, native, sizeof(copy));
    CHECK(port_forge_write(dst, native, sizeof(native)));
    CHECK(!memcmp(native, copy, sizeof(copy)));
    CHECK(port_storage_path(dst, PORT_STORAGE_READ, path, NULL));
    CHECK(!port_host_read_file(path, scratch, sizeof(scratch), &size));
    CHECK(size == PORT_FORGE_FILE_SIZE && !memcmp(scratch, "_blf", 4));
    CHECK(!memcmp(scratch + 0x138, "mapv", 4) && !memcmp(scratch + 0xe1d8, "_eof", 4));
    CHECK(port_forge_read(dst, copy, sizeof(copy)));
    copy[0x148 + 0xfd] = 0xff;
    CHECK(!port_forge_write(dst, copy, sizeof(copy)));
    CHECK(port_forge_read(dst, copy, sizeof(copy))); // failed overwrite preserved the good map
    CHECK(!port_content_close("Save"));
    CHECK(!port_content_list(owner, title, 1, 0, items, 4, &n, &total) && n == 2);
    CHECK(!port_content_list(owner + 1, title, 1, 0, items, 4, &n, &total) && n == 1);
    CHECK(!port_content_open("Save", &saved, 3, &disposition));
    memset(metadata + 8, 0, 32);
    memcpy(metadata + 8, "E\0d\0i\0t\0e\0d\0", 12);
    CHECK(port_forge_rewrite(dst, dst, metadata));
    CHECK(!port_content_close("Save"));
    CHECK(!port_content_list(owner, title, 1, 0, items, 4, &n, &total) && n == 2);
    CHECK(items[1].display_name[0] == 'E' && items[1].display_name[1] == 'd');
    CHECK(!port_content_list(owner, title, 1, 1, items, 1, &n, &total) && n == 1 && total == 2);
    CHECK(!port_content_open("Reopen", &items[0], 3, &disposition));
    CHECK(port_forge_read("Reopen:\\sandbox.map", copy, sizeof(copy)));
    CHECK(!memcmp(copy + 0x40, metadata, sizeof(metadata)));
    CHECK(!port_content_close("Reopen"));
    port_content_package reserved = saved;
    strcpy(reserved.file_name, "forge");
    CHECK(port_content_delete(&reserved) != 0);
    CHECK(port_content_open("Bad", &reserved, 2, &disposition) != 0);

    // A file renamed outside the game gets a stable lookup key. Its embedded
    // title and ID can duplicate a shared map without hiding either copy.
    CHECK(port_storage_data_file("content/1000000000000001/4D5307E6/00000001/forge/My copy.blf", path));
    CHECK(!port_host_write_file_durable(path, raw, PORT_FORGE_FILE_SIZE));
    CHECK(!port_content_list(owner, title, 1, 0, items, 4, &n, &total) && n == 3);
    CHECK(!strncmp(items[1].file_name, "usermap-p", 9));
    CHECK(!port_content_open("Private", &items[1], 3, &disposition));
    CHECK(port_forge_read("Private:\\sandbox.map", copy, sizeof(copy)));
    CHECK(!port_content_close("Private"));
    CHECK(!port_content_delete(&items[1]));
    CHECK(port_content_open("Gone", &items[1], 3, &disposition) != 0);

    // Native (old PC) sandbox.map remains readable. Copy it into a new plain BLF.
    char directory[PORT_STORAGE_PATH];
    CHECK(port_storage_data_file("content/1000000000000001/4D5307E6/00000001/usermap00000000516eeef92/sandbox.map", path));
    CHECK(!port_host_write_file_durable(path, native, sizeof(native)));
    port_content_package old = saved;
    strcpy(old.file_name, "usermap00000000516EEEF92");
    CHECK(!port_content_open("Old", &old, 3, &disposition));
    CHECK(port_storage_mounted_root("Old", directory) && port_host_directory_exists(directory));
    CHECK(port_forge_read("Old:\\sandbox.map", copy, sizeof(copy)));
    CHECK(!memcmp(copy, native, sizeof(copy)));
    CHECK(!port_content_close("Source"));
    port_content_package other = saved;
    strcpy(other.file_name, "usermap00000000516EEEF93");
    CHECK(!port_content_open("Copy", &other, 4, &disposition));
    CHECK(port_forge_rewrite("Old:\\sandbox.map", "Copy:\\sandbox.map", metadata));
    CHECK(port_forge_read("Copy:\\sandbox.map", copy, sizeof(copy)));
    CHECK(!memcmp(copy + 0x40, metadata, sizeof(metadata)));
    CHECK(!memcmp(copy + 0x150, metadata + 8, 32));
    CHECK(!port_content_close("Copy"));
    CHECK(!port_content_delete(&other));
    CHECK(!port_content_close("Old"));
    CHECK(!port_content_list(owner, title, 1, 0, items, 4, &n, &total) && n == 3);
    return 0;
}
