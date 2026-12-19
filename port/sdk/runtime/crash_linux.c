// port/sdk/runtime (Linux host): reports for headless runs, as on Windows. Resolve the addresses with the link map
// (BUILD_DIR/stage1/halo3.map); the stage-1 build keeps frame pointers.
//   poison    a fault on a poisoned datum (stub_report.c) is reported by name, not as a crash;
//   crash     on SIGSEGV, SIGBUS, SIGILL or SIGFPE, prints the signal, the faulting address and the return addresses
//             along the frame-pointer chain, then exits with 6;
//   watchdog  PORT_WATCHDOG=SECONDS: after that long, samples the main thread five times, 200 ms apart, then exits
//             with 8.
#define _GNU_SOURCE
#include "port_runtime.h"
#include "diagnostics.h"

#include <link.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <ucontext.h>
#include <unistd.h>

static void port_write_hex(unsigned long value)
{
    char text[2 * sizeof(value) + 3] = "0x";
    for (int i = (int)sizeof(text) - 2; i >= 2; i--, value >>= 4)
        text[i] = "0123456789abcdef"[value & 15];
    port_write_error(text);
}

// Record the executable range at startup. Never take the loader lock in a signal handler.
static unsigned long port_image_base, port_code_begin, port_code_end;

static int port_find_code(struct dl_phdr_info *info, size_t size, void *unused)
{
    (void)size;
    (void)unused;
    if (info->dlpi_name && info->dlpi_name[0])
        return 0;
    for (unsigned i = 0; i < info->dlpi_phnum; ++i) {
        const ElfW(Phdr) *segment = &info->dlpi_phdr[i];
        if (segment->p_type == PT_LOAD && segment->p_offset == 0)
            port_image_base = info->dlpi_addr + segment->p_vaddr;
        if (segment->p_type == PT_LOAD && (segment->p_flags & PF_X)) {
            port_code_begin = info->dlpi_addr + segment->p_vaddr;
            port_code_end = port_code_begin + segment->p_memsz;
            break;
        }
    }
    return 1;
}

// A page can be mapped but unreadable (e.g. a stack guard). Let the kernel
// copy what it can without risking a second fault inside the signal handler.
static size_t port_read_words(const unsigned long *address, unsigned long *words, size_t count)
{
    struct iovec local = {words, count * sizeof(*words)}, remote = {(void *)address, local.iov_len};
    ssize_t bytes = process_vm_readv(getpid(), &local, 1, &remote, 1, 0);
    return bytes > 0 ? (size_t)bytes / sizeof(*words) : 0;
}

// A bad return can destroy the frame chain. Report possible callers separately
// from confirmed frames, without dumping the rest of the thread's stack.
static void port_write_stack(const unsigned long *stack)
{
    unsigned long words[512];
    size_t count = port_read_words(stack, words, sizeof(words) / sizeof(*words));
    port_write_error("port: stack:");
    for (size_t i = 0; i < count && i < 16; ++i) {
        port_write_error(" ");
        port_write_hex(words[i]);
    }
    port_write_error(count ? "\n" : " unavailable\n");
    unsigned found = 0;
    for (size_t i = 0; i < count && found < 16; ++i) {
        if (words[i] < port_code_begin || words[i] >= port_code_end)
            continue;
        port_diag_stack((unsigned)(words[i] - port_image_base));
        port_write_error(found++ ? " " : "port: possible game callers: ");
        port_write_hex(words[i]);
    }
    if (found)
        port_write_error("\n");
}

static void port_write_frames(unsigned long eip, unsigned long ebp)
{
    port_write_error("port: at ");
    port_write_hex(eip);
    port_write_error(", frames:");
    unsigned long frame[2];
    for (int depth = 0; depth < 24 && ebp && !(ebp & 3) &&
         port_read_words((const unsigned long *)ebp, frame, 2) == 2; ++depth) {
        port_write_error(" ");
        port_write_hex(frame[1]);
        if (frame[1] >= port_code_begin && frame[1] < port_code_end)
            port_diag_stack((unsigned)(frame[1] - port_image_base));
        if (frame[0] <= ebp)
            break;
        ebp = frame[0];
    }
    port_write_error("\n");
}

#ifdef __x86_64__
#define PORT_REG_IP REG_RIP
#define PORT_REG_BP REG_RBP
#define PORT_REG_SP REG_RSP
#else
#define PORT_REG_IP REG_EIP
#define PORT_REG_BP REG_EBP
#define PORT_REG_SP REG_ESP
#endif

static void port_crash_handler(int signal_number, siginfo_t *info, void *context)
{
    if (signal_number == SIGSEGV && port_poisoned_access(info->si_addr))
        return; // the datum is accessible now: the access runs again
    const ucontext_t *uc = (const ucontext_t *)context;
#if defined(PORT_GAME_DIAGNOSTICS)
    const unsigned long pc = (unsigned long)uc->uc_mcontext.gregs[PORT_REG_IP];
    port_diag_fault(PD_STATE_FAULT, (unsigned)signal_number,
        pc >= port_code_begin && pc < port_code_end ? (unsigned)(pc - port_image_base) : 0, 0);
#endif
    port_write_error("port: signal ");
    port_write_error(signal_number == SIGSEGV ? "SIGSEGV" : signal_number == SIGBUS ? "SIGBUS"
                     : signal_number == SIGILL ? "SIGILL" : "SIGFPE");
    port_write_error(" at address ");
    port_write_hex((unsigned long)info->si_addr);
    port_write_error("\nport: image base ");
    port_write_hex(port_image_base);
    port_write_error("\n");
    port_write_error(syscall(SYS_gettid) == getpid() ? "port: main thread\n" : "port: worker thread\n");
    port_write_frames((unsigned long)uc->uc_mcontext.gregs[PORT_REG_IP], (unsigned long)uc->uc_mcontext.gregs[PORT_REG_BP]);
    // the words at the stack pointer: a call through a bad pointer leaves its caller's return address on top, where
    // the frame chain (EBP/RBP) has nothing to show
    port_write_stack((const unsigned long *)uc->uc_mcontext.gregs[PORT_REG_SP]);
    port_exit(6);
}

// The watchdog interrupts the main thread with SIGPROF; the handler prints where it is.
static pthread_t port_main_thread;
static unsigned int port_watchdog_seconds;

static void port_sample_handler(int signal_number, siginfo_t *info, void *context)
{
    (void)signal_number; (void)info;
    const ucontext_t *uc = (const ucontext_t *)context;
    port_write_frames((unsigned long)uc->uc_mcontext.gregs[PORT_REG_IP], (unsigned long)uc->uc_mcontext.gregs[PORT_REG_BP]);
}

static void *port_watchdog(void *parameter)
{
    (void)parameter;
    sleep(port_watchdog_seconds);
    port_diag_fault(PD_STATE_WATCHDOG, 8, 0, 0);
    port_write_error("port: watchdog: main thread samples\n");
    for (int sample = 0; sample < 5; sample++) {
        pthread_kill(port_main_thread, SIGPROF);
        usleep(200000);
    }
    port_exit(8);
    return 0;
}

static void port_on_signal(int signal_number, void (*handler)(int, siginfo_t *, void *))
{
    struct sigaction action;
    memset(&action, 0, sizeof(action));
    action.sa_sigaction = handler;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESTART;
    sigemptyset(&action.sa_mask);
    sigaction(signal_number, &action, 0);
}

void port_install_crash_handler(void)
{
    dl_iterate_phdr(port_find_code, 0);
    // An alternate signal stack, so a stack overflow is reported too.
    static unsigned char alternate_stack[64 * 1024];
    stack_t stack = {alternate_stack, 0, sizeof(alternate_stack)};
    sigaltstack(&stack, 0);
    port_on_signal(SIGSEGV, port_crash_handler);
    port_on_signal(SIGBUS, port_crash_handler);
    port_on_signal(SIGILL, port_crash_handler);
    port_on_signal(SIGFPE, port_crash_handler);
    const char *seconds = getenv("PORT_WATCHDOG");
    if (seconds == 0 || atoi(seconds) <= 0)
        return;
    port_watchdog_seconds = (unsigned int)atoi(seconds);
    port_main_thread = pthread_self();
    port_on_signal(SIGPROF, port_sample_handler);
    pthread_t watchdog;
    pthread_create(&watchdog, 0, port_watchdog, 0);
}

void port_set_page_access(void *address, unsigned long size, int accessible)
{
    port_set_page_protection(address, size, accessible ? PORT_ACCESS_READ_WRITE : PORT_ACCESS_NONE);
}

void port_set_page_protection(void *address, unsigned long size, int access)
{
    // mprotect takes whole pages: round the range out.
    unsigned long first = (unsigned long)address & ~0xffful;
    unsigned long end = ((unsigned long)address + size + 0xfff) & ~0xffful;
    int protect = access == PORT_ACCESS_NONE ? PROT_NONE : access == PORT_ACCESS_READ ? PROT_READ : PROT_READ | PROT_WRITE;
    mprotect((void *)first, end - first, protect);
}
