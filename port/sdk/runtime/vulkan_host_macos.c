// port/sdk/runtime (macOS host): opens MoltenVK. RTLD_LOCAL keeps the loader's symbols out of the
// global namespace, where the game's own names live. Interface: port/sdk/d3d/vulkan_host.h.
#include "../d3d/vulkan_host.h"

#include <dlfcn.h>

void *port_vk_load_library(void)
{
    // MoltenVK implements Vulkan over Metal and exports the Vulkan entry points itself (no loader, no ICD manifest). The
    // app bundle's copy first, then Homebrew's, then the dynamic linker's search path.
    static const char *const candidates[] = {
        "@executable_path/lib/libMoltenVK.dylib",
        "@executable_path/../Frameworks/libMoltenVK.dylib",
        "/opt/homebrew/opt/molten-vk/lib/libMoltenVK.dylib",
        "/usr/local/opt/molten-vk/lib/libMoltenVK.dylib",
        "libMoltenVK.dylib",
    };
    for (unsigned i = 0; i < sizeof(candidates) / sizeof(candidates[0]); i++) {
        void *library = dlopen(candidates[i], RTLD_NOW | RTLD_LOCAL);
        if (library != 0)
            return library;
    }
    return 0;
}

void *port_vk_get_proc_addr(void *library, const char *name)
{
    return library != 0 ? dlsym(library, name) : 0;
}

void port_vk_unload_library(void *library)
{
    if (library != 0)
        dlclose(library);
}
