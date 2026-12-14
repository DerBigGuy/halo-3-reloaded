// File boundary between the native game structures and loose Xbox Forge BLFs.
#include "forge_blf.h"
#include "storage.h"
#include "storage_host.h"
#include "../../../include/saved_games/forge_files.h"

void *PORT_MS_ABI GetProcessHeap(void);
void *PORT_MS_ABI RtlAllocateHeap(void *heap, unsigned int flags, __SIZE_TYPE__ size);
int PORT_MS_ABI RtlFreeHeap(void *heap, unsigned int flags, void *memory);

static unsigned char *load_map(const char *xbox_path)
{
    char path[PORT_STORAGE_PATH];
    unsigned int size = 0;
    if (!port_storage_path(xbox_path, PORT_STORAGE_READ, path, 0))
        return 0;
    unsigned char *file = RtlAllocateHeap(GetProcessHeap(), 0, PORT_FORGE_MAX_SIZE);
    if (!file)
        return 0;
    if (port_host_read_file(path, file, PORT_FORGE_MAX_SIZE, &size) || !port_forge_blf_decode(file, size)) {
        RtlFreeHeap(GetProcessHeap(), 0, file);
        return 0;
    }
    return file;
}

int PORT_MS_ABI port_forge_read(const char *path, void *native_file, unsigned int capacity)
{
    if (!native_file || capacity != PORT_FORGE_NATIVE_SIZE)
        return 0;
    unsigned char *file = load_map(path);
    if (!file)
        return 0;
    port_forge_blf_prepare_play(file);
    __builtin_memcpy(native_file, file, PORT_FORGE_FILE_SIZE);
    __builtin_memset((unsigned char *)native_file + PORT_FORGE_FILE_SIZE, 0, capacity - PORT_FORGE_FILE_SIZE);
    RtlFreeHeap(GetProcessHeap(), 0, file);
    return 1;
}

static int save_map(const char *path, unsigned char *file)
{
    int ok = port_forge_blf_encode(file, PORT_FORGE_FILE_SIZE) &&
        port_storage_write_file_atomic(path, file, PORT_FORGE_FILE_SIZE) == 0;
    RtlFreeHeap(GetProcessHeap(), 0, file);
    return ok;
}

int PORT_MS_ABI port_forge_write(const char *path, const void *native_file, unsigned int size)
{
    if (!native_file || size != PORT_FORGE_NATIVE_SIZE)
        return 0;
    // Save As and Save share a caller-owned native buffer. Never swap it in place.
    unsigned char *file = RtlAllocateHeap(GetProcessHeap(), 0, PORT_FORGE_FILE_SIZE);
    if (!file)
        return 0;
    __builtin_memcpy(file, native_file, PORT_FORGE_FILE_SIZE);
    __builtin_memset(file + PORT_FORGE_VARIANT - 4, 0, 4);
    __builtin_memset(file + PORT_FORGE_FOOTER - 4, 0, 4);
    unsigned int offset = PORT_FORGE_FOOTER;
    __builtin_memcpy(file + PORT_FORGE_FOOTER + 12, &offset, sizeof(offset));
    return save_map(path, file);
}

int PORT_MS_ABI port_forge_metadata(const void *prefix, unsigned int size, void *metadata)
{
    return port_forge_blf_header(prefix, size, metadata);
}

int PORT_MS_ABI port_forge_rewrite(const char *source, const char *destination, const void *metadata)
{
    if (!metadata)
        return 0;
    unsigned char *file = load_map(source);
    if (!file)
        return 0;
    // Match map_variant_set_metadata: the catalogue owns the unique ID. Update
    // both records in a single replacement so a failed edit leaves the old file.
    __builtin_memcpy(file + PORT_FORGE_METADATA, metadata, PORT_FORGE_METADATA_SIZE);
    __builtin_memcpy(file + PORT_FORGE_VARIANT, metadata, PORT_FORGE_METADATA_SIZE);
    __builtin_memset(file + PORT_FORGE_VARIANT, 0, 8);
    file[PORT_FORGE_VARIANT + 0x129] = 0;
    return save_map(destination, file);
}
