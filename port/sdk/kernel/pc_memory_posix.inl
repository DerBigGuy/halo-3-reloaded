// x86-64 Linux and macOS. Tag conversion needs a representable 32-bit
// address. Keep MAP_32BIT so arenas can also use gaps below the game window.
void *port_tag_arena_alloc(port_size size)
{
    void *base = mmap(0, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    if (base != MAP_FAILED && (!base || (port_size)base >= 0x100000000ull ||
        size > 0x100000000ull - (port_size)base)) {
        munmap(base, size);
        base = MAP_FAILED;
    }
    return base == MAP_FAILED ? 0 : base;
}

void port_tag_arena_free(void *base, port_size size)
{
    if (base) munmap(base, size);
}

// Keep game-visible virtual/physical allocations below 4 GB so 32-bit s_tag_pointer<T> slots and any legacy
// 32-bit pointer truncations stay valid while Vulkan/X11/audio/host allocations freely use full 64-bit space.
// Skips [0xA0000000, 0xE0000000) which is reserved for the Xbox physical window and its cached read-only alias.
static port_size port_low4g_cursor = PORT_LOW4G_LO;
static pthread_mutex_t port_low4g_lock = PTHREAD_MUTEX_INITIALIZER;

static void *port_mmap_game(port_size size, port_size align, int prot, int flags)
{
    if (!size || size > PORT_LOW4G_HOLE_BEGIN - PORT_LOW4G_LO || align > PORT_LOW4G_HI ||
        (align & (align - 1)) != 0)
        return MAP_FAILED;
    if (align < PORT_LOW4G_GRANULE)
        align = PORT_LOW4G_GRANULE;
    const port_size lo = PORT_LOW4G_LO;
    const port_size hole_lo = PORT_XBOX_PHYSICAL_WINDOW;
    const port_size hole_hi = PORT_LOW4G_HOLE_END;
    const port_size hi = PORT_LOW4G_HI;
    pthread_mutex_lock(&port_low4g_lock);
    port_size start = (port_low4g_cursor + align - 1) & ~(align - 1);
    if (start < lo || start + size > hi)
        start = (lo + align - 1) & ~(align - 1);
    port_size cand = start;
    for (int pass = 0; pass < 2; pass++) {
        while (cand + size <= hi && (!pass || cand < start)) {
            if (cand < hole_hi && cand + size > hole_lo) {
                cand = (hole_hi + align - 1) & ~(align - 1);
                continue;
            }
            void *p = mmap((void *)cand, size, prot, flags | MAP_FIXED_NOREPLACE, -1, 0);
            if (p == (void *)cand) {
                port_low4g_cursor = (cand + size + PORT_LOW4G_GRANULE - 1) & ~(PORT_LOW4G_GRANULE - 1);
                pthread_mutex_unlock(&port_low4g_lock);
                return p;
            }
            // Kernels that ignore MAP_FIXED_NOREPLACE can return a different
            // address. A game pointer may never escape the search window.
            if (p != MAP_FAILED) {
                munmap(p, size);
            } else if (errno != EEXIST) {
                pthread_mutex_unlock(&port_low4g_lock);
                return MAP_FAILED;
            }
            cand += align;
        }
        cand = (lo + align - 1) & ~(align - 1);
    }
    pthread_mutex_unlock(&port_low4g_lock);
    return MAP_FAILED;
}
