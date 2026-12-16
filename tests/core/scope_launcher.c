#include "posix_feature.h"

#include <stdio.h>
#include <stdlib.h>

#if defined(_WIN32)
#include <process.h>
#include <sys/types.h>

/* _spawnl joins arguments with spaces without quoting them. */
static void quote(char *out, size_t cap, const char *s)
{
    snprintf(out, cap, "\"%s\"", s);
}

int main(int argc, char **argv)
{
    intptr_t first;
    intptr_t second;
    int first_status = 0;
    int second_status = 0;
    char worker_a[1024];
    char worker_b[1024];
    char directory[1024];
    if (argc != 5) {
        fprintf(stderr, "usage: %s <worker-a> <worker-b> <dir> <size>\n", argv[0]);
        return 2;
    }
    quote(worker_a, sizeof(worker_a), argv[1]);
    quote(worker_b, sizeof(worker_b), argv[2]);
    quote(directory, sizeof(directory), argv[3]);
    first = _spawnl(_P_NOWAIT, argv[1], worker_a, "a", directory, argv[4], NULL);
    if (first < 0) {
        return 3;
    }
    second = _spawnl(_P_NOWAIT, argv[2], worker_b, "b", directory, argv[4], NULL);
    if (second < 0) {
        return 4;
    }
    _cwait(&first_status, (intptr_t)first, 0);
    _cwait(&second_status, (intptr_t)second, 0);
    return first_status == 0 && second_status == 0 ? 0 : 1;
}
#else
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

static pid_t start_worker(const char *path,
                          const char *role,
                          const char *directory,
                          const char *size)
{
    pid_t pid = fork();
    if (pid == 0) {
        execl(path, path, role, directory, size, (char *)NULL);
        _exit(127);
    }
    return pid;
}

int main(int argc, char **argv)
{
    pid_t first;
    pid_t second;
    int first_status = 0;
    int second_status = 0;
    if (argc != 5) {
        fprintf(stderr, "usage: %s <worker-a> <worker-b> <dir> <size>\n", argv[0]);
        return 2;
    }
    first = start_worker(argv[1], "a", argv[3], argv[4]);
    if (first < 0) {
        return 3;
    }
    second = start_worker(argv[2], "b", argv[3], argv[4]);
    if (second < 0) {
        return 4;
    }
    waitpid(first, &first_status, 0);
    waitpid(second, &second_status, 0);
    return WIFEXITED(first_status) && WEXITSTATUS(first_status) == 0 &&
                   WIFEXITED(second_status) && WEXITSTATUS(second_status) == 0
               ? 0
               : 1;
}
#endif
