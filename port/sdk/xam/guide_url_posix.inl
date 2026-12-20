#include <spawn.h>
#include <sys/wait.h>
#include <errno.h>

int guide_host_open_file_url(const char *url)
{
    extern char **environ;
#ifdef __APPLE__
    char *program = "/usr/bin/open";
#else
    char *program = "/usr/bin/xdg-open";
#endif
    char *args[] = { program, (char *)url, 0 };
    pid_t pid;
    if (posix_spawn(&pid, args[0], 0, 0, args, environ) != 0) return 0;
    int status;
    while (waitpid(pid, &status, 0) < 0)
        if (errno != EINTR) return 0;
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}
