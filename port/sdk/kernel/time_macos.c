// port/sdk/kernel (macOS host): time. The performance counter runs at the Xbox 360's time-base rate, 50 MHz, so
// the counter, its frequency and __mftb agree with each other and with the console.
#include <mach/mach_time.h>
#include <pthread/qos.h>
#include <pthread.h>
#include <time.h>

#define PORT_TIME_BASE_HZ 50000000ull
#define PORT_SPIN_TICKS (PORT_TIME_BASE_HZ * 400ull / 1000000ull)

static unsigned long long port_time_base(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (unsigned long long)now.tv_sec * PORT_TIME_BASE_HZ + (unsigned long long)now.tv_nsec / 20;
}

int PORT_MS_ABI QueryPerformanceCounter(long long *count)
{
    *count = (long long)port_time_base();
    return 1;
}

int PORT_MS_ABI QueryPerformanceFrequency(long long *frequency)
{
    *frequency = (long long)PORT_TIME_BASE_HZ;
    return 1;
}

static pthread_once_t tick_origin_once = PTHREAD_ONCE_INIT;
static unsigned long long tick_origin;

static void initialize_tick_origin(void)
{
    tick_origin = port_time_base();
}

unsigned long PORT_MS_ABI GetTickCount(void)
{
    pthread_once(&tick_origin_once, initialize_tick_origin);
    // Like the Windows port, start above zero so sentinel timestamps are valid and host uptime can't
    // make the game's signed 32-bit lobby timers start negative.
    return (unsigned long)(10000ull + (port_time_base() - tick_origin) / (PORT_TIME_BASE_HZ / 1000ull));
}

unsigned long long PORT_MS_ABI __mftb(void)
{
    return port_time_base();
}

// FILETIME: 100 ns units since 1601-01-01, as two 32-bit words (low, high).
void PORT_MS_ABI GetSystemTimeAsFileTime(unsigned int *file_time)
{
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    unsigned long long ticks = (unsigned long long)now.tv_sec * 10000000ull + (unsigned long long)now.tv_nsec / 100
        + 116444736000000000ull;
    file_time[0] = (unsigned int)ticks;
    file_time[1] = (unsigned int)(ticks >> 32);
}

int PORT_MS_ABI CompareFileTime(const unsigned int *first, const unsigned int *second)
{
    unsigned long long a = ((unsigned long long)first[1] << 32) | first[0];
    unsigned long long b = ((unsigned long long)second[1] << 32) | second[0];
    return a < b ? -1 : a > b ? 1 : 0;
}

// SYSTEMTIME: year, month, day of week, day, hour, minute, second, milliseconds (16 bits each).
void PORT_MS_ABI GetLocalTime(unsigned short *system_time)
{
    struct timespec now;
    struct tm local;
    clock_gettime(CLOCK_REALTIME, &now);
    localtime_r(&now.tv_sec, &local);
    system_time[0] = (unsigned short)(local.tm_year + 1900);
    system_time[1] = (unsigned short)(local.tm_mon + 1);
    system_time[2] = (unsigned short)local.tm_wday;
    system_time[3] = (unsigned short)local.tm_mday;
    system_time[4] = (unsigned short)local.tm_hour;
    system_time[5] = (unsigned short)local.tm_min;
    system_time[6] = (unsigned short)local.tm_sec;
    system_time[7] = (unsigned short)(now.tv_nsec / 1000000);
}

// The only precise sleeper is the device's software blank thread.
void PORT_MS_ABI port_time_init_blank_thread(void)
{
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
}

void PORT_MS_ABI port_sleep_until_counter(long long counter)
{
    if (counter <= 0)
        return;
    const unsigned long long deadline = (unsigned long long)counter;
    static mach_timebase_info_data_t scale;
    if (!__atomic_load_n(&scale.denom, __ATOMIC_ACQUIRE)) {
        mach_timebase_info_data_t info;
        mach_timebase_info(&info);
        __atomic_store_n(&scale.numer, info.numer, __ATOMIC_RELAXED);
        __atomic_store_n(&scale.denom, info.denom, __ATOMIC_RELEASE);
    }
    const unsigned long long numer = scale.numer;
    const unsigned long long denom = scale.denom;
    for (;;) {
        // CLOCK_MONOTONIC and mach_absolute_time have different epochs. Convert
        // only the remaining duration, and re-sample after an interrupted wait.
        const uint64_t absolute = mach_absolute_time();
        const unsigned long long now = port_time_base();
        if (now >= deadline || deadline - now <= PORT_SPIN_TICKS)
            break;
        const unsigned long long ns = (deadline - now - PORT_SPIN_TICKS) * 20ull;
        const uint64_t ticks = (uint64_t)(((__uint128_t)ns * denom) / numer);
        mach_wait_until(absolute + ticks);
    }
    while (port_time_base() < deadline)
        port_spin_wait_hint();
}
