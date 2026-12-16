// Give the Xbox layout a valid but unrelated task so a bad lookup fails cleanly.
#include <cstdio>
#include <cstdlib>
#include <new>
#include <string>

static void check(bool condition, const char *message)
{
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}

struct s_memory_pool {};
struct c_overlapped_task {
    virtual ~c_overlapped_task() = default;
};
struct c_virtual_keyboard_task : c_overlapped_task {
    ~c_virtual_keyboard_task() override;
};
struct s_overlapped_dispose_globals {
    s_memory_pool *memory_pool;
    char intervening_globals[0x1d4 - 4];
    c_overlapped_task *virtual_keyboard_task;
};

static s_memory_pool pool;
static s_overlapped_dispose_globals layout;
static s_memory_pool *&g_overlapped_memory_pool = layout.memory_pool;
static c_virtual_keyboard_task *g_virtual_keyboard_task_instance;
alignas(c_virtual_keyboard_task) static unsigned char storage[sizeof(c_virtual_keyboard_task)];
static std::string events;

static void overlapped_task_wait_for_all_tasks_to_finish() { events += "wait "; }

c_virtual_keyboard_task::~c_virtual_keyboard_task()
{
    check(!g_virtual_keyboard_task_instance, "Keyboard still published during destruction");
    events += "destroy ";
}

static void overlapped_free(void *task)
{
    check(task == storage, "Shutdown freed an unrelated task at the Xbox offset");
    check(g_overlapped_memory_pool == &pool, "Keyboard freed after pool disposal");
    events += "free ";
}

static void memory_pool_dispose(s_memory_pool *value)
{
    check(value == &pool, "Wrong pool disposed");
    events += "dispose ";
}

#include "keyboard_disposal.inl"

int main()
{
    c_overlapped_task decoy;
    layout.virtual_keyboard_task = &decoy;
    g_overlapped_memory_pool = &pool;
    g_virtual_keyboard_task_instance = new (storage) c_virtual_keyboard_task;
    overlapped_dispose();
    check(events == "wait destroy free dispose ", "Incorrect keyboard shutdown order");
    check(!g_virtual_keyboard_task_instance && !g_overlapped_memory_pool, "Dangling globals");

    events.clear();
    overlapped_dispose();
    check(events == "wait ", "Repeated shutdown released a resource twice");

    events.clear();
    g_overlapped_memory_pool = &pool;
    overlapped_dispose();
    check(events == "wait dispose " && !g_overlapped_memory_pool, "Shutdown without keyboard failed");
    check(layout.virtual_keyboard_task == &decoy, "Shutdown modified an unrelated global");
}
