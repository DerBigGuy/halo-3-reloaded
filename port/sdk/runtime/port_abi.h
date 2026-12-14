// The game and SDK use the Microsoft calling convention. Host implementations use PORT_MS_ABI at
// that boundary when compiled for x86_64 Unix or ARM64 macOS.
#ifndef PORT_ABI_H
#define PORT_ABI_H

#if defined(__x86_64__) && !defined(_WIN32)
#define PORT_MS_ABI __attribute__((ms_abi))
#define PORT_SYSV_ABI __attribute__((sysv_abi))
#elif defined(__APPLE__) && defined(__aarch64__)
#define PORT_MS_ABI __attribute__((ms_abi))
#define PORT_SYSV_ABI
#else
#define PORT_MS_ABI
#define PORT_SYSV_ABI
#endif

// A processor hint for short waits on an atomic value.
static inline void port_spin_wait_hint(void)
{
#if defined(__aarch64__)
    __builtin_arm_yield();
#else
    __builtin_ia32_pause();
#endif
}

#endif
