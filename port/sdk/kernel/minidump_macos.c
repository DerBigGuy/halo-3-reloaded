// port/sdk/kernel (macOS host): the loaded-module and address-space queries of the game's minidump writer and tag
// resource thread lock (cseries/xenon_minidump.cpp, cache/tag_resource_cache_thread_lock.cpp). Retail answers them
// from the Xbox kernel (0x826f2c18..0x826f33f0: the loader's module list, each module's PE section table, the page
// protections of the title's address ranges); here the process's loaded objects (_dyld_image_count: the executable, then its
// shared libraries), their Mach-O segments, and mach_vm_region for the readable ranges.
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef unsigned int port_dword;

typedef struct port_minidump_module_info { // s_xenon_minidump_module_info, 280 bytes
    port_dword image_base, image_size, timestamp, checksum, flags; // flags bit 0: a shared library (a DLL)
    char filename[260];
} port_minidump_module_info;

typedef struct port_module_section { // the PE section record retail reads: address, size, name
    port_dword address, size;
    char name[8];
} port_module_section;

typedef struct port_memory_range {
    port_dword address, size, protection; // protection: 4 (PAGE_READWRITE) as retail reports
} port_memory_range;

static const struct mach_header_64 *port_module_header(long index)
{
    return index >= 0 && (uint32_t)index < _dyld_image_count()
        ? (const struct mach_header_64 *)_dyld_get_image_header((uint32_t)index) : 0;
}

// Fills what the caller asked for from the index'th loaded image; 0 when there is none.
static int port_module_query_run(long wanted, port_minidump_module_info *info, long section,
                                 port_module_section *section_out, long *section_count)
{
    const struct mach_header_64 *header = port_module_header(wanted);
    if (header == 0)
        return 0;
    const intptr_t slide = _dyld_get_image_vmaddr_slide((uint32_t)wanted);
    unsigned long low = ~0ul, high = 0;
    long loads = 0;
    const struct load_command *command = (const struct load_command *)(header + 1);
    for (uint32_t i = 0; i < header->ncmds; i++, command = (const struct load_command *)((const char *)command + command->cmdsize)) {
        if (command->cmd != LC_SEGMENT_64)
            continue;
        const struct segment_command_64 *segment = (const struct segment_command_64 *)command;
        if (segment->vmsize == 0 || strcmp(segment->segname, "__PAGEZERO") == 0)
            continue;
        const unsigned long start = segment->vmaddr + (unsigned long)slide, end = start + segment->vmsize;
        if (start < low)
            low = start;
        if (end > high)
            high = end;
        if (section_out != 0 && loads == section) {
            section_out->address = (port_dword)start;
            section_out->size = (port_dword)segment->vmsize;
            const char *name = (segment->initprot & VM_PROT_EXECUTE) ? ".text" : (segment->initprot & VM_PROT_WRITE) ? ".data" : ".rdata";
            memset(section_out->name, 0, sizeof(section_out->name));
            memcpy(section_out->name, name, strlen(name));
        }
        loads++;
    }
    if (section_count != 0)
        *section_count = loads;
    if (info != 0) {
        memset(info, 0, sizeof(*info));
        info->image_base = (port_dword)low;
        info->image_size = (port_dword)(high > low ? high - low : 0);
        info->flags = wanted != 0 ? 1u : 0u;
        snprintf(info->filename, sizeof(info->filename), "%s", _dyld_get_image_name((uint32_t)wanted));
    }
    return 1;
}

long long PORT_MS_ABI xenon_minidump_get_loaded_module_count(void)
{
    return (long long)_dyld_image_count();
}

int PORT_MS_ABI xenon_minidump_get_module_info(int module, port_minidump_module_info *info)
{
    memset(info, 0, sizeof(*info));
    return module >= 0 && port_module_query_run(module, info, -1, 0, 0);
}

int PORT_MS_ABI tag_resource_cache_module_section_count(int module)
{
    long count = 0;
    return module >= 0 && port_module_query_run(module, 0, -1, 0, &count) ? (int)count : 0;
}

int PORT_MS_ABI tag_resource_cache_module_get_section(int module, unsigned int section_index, port_module_section *section)
{
    long count = 0;
    return module >= 0 && port_module_query_run(module, 0, (long)section_index, section, &count) && (long)section_index < count;
}

// The next readable range at or above `address` (a handle: 0 starts the walk) in the 32-bit address space: fills
// *range and returns where the walk continues (the range's end), or 0 when no readable memory is left.
int PORT_MS_ABI tag_resource_cache_next_readable_memory_range(int address, port_memory_range *range)
{
    range->address = range->size = range->protection = 0;
    mach_vm_address_t start = (unsigned long)(unsigned int)address;
    for (;;) {
        mach_vm_size_t size = 0;
        vm_region_basic_info_data_64_t info;
        mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
        mach_port_t object;
        if (mach_vm_region(mach_task_self(), &start, &size, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info, &count, &object) != KERN_SUCCESS
            || start >= 0x100000000ull)
            return 0;
        if (info.protection & VM_PROT_READ) {
            const mach_vm_address_t from = (unsigned long)(unsigned int)address;
            const mach_vm_address_t begin = start < from ? from : start;
            const mach_vm_address_t end = start + size > 0x100000000ull ? 0xffffffffull : start + size;
            range->address = (port_dword)begin;
            range->size = (port_dword)(end - begin);
            range->protection = 4;
            return (int)end;
        }
        start += size;
    }
}
