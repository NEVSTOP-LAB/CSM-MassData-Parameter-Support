#include "posix_feature.h"
#include "csm_massdata.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
typedef HANDLE worker_thread_t;
#define THREAD_RETURN DWORD WINAPI
#define THREAD_RETURN_VALUE return 0
#else
#include <pthread.h>
#include <time.h>
#include <unistd.h>
typedef pthread_t worker_thread_t;
#define THREAD_RETURN void *
#define THREAD_RETURN_VALUE return NULL
#endif

#define MAX_THREADS 16

typedef struct load_s {
    char argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    double deadline;
    volatile long failures;
} load_t;

static double now_seconds(void)
{
#if defined(_WIN32)
    LARGE_INTEGER frequency;
    LARGE_INTEGER counter;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&counter);
    return (double)counter.QuadPart / (double)frequency.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
#endif
}

static void sleep_ms(unsigned ms)
{
#if defined(_WIN32)
    Sleep((DWORD)ms);
#else
    struct timespec request;
    request.tv_sec = (time_t)(ms / 1000u);
    request.tv_nsec = (long)(ms % 1000u) * 1000000L;
    (void)nanosleep(&request, NULL);
#endif
}

static THREAD_RETURN reader_loop(void *opaque)
{
    load_t *load = (load_t *)opaque;
    unsigned char out[256];
    size_t out_size = 0;
    while (now_seconds() < load->deadline) {
        if (CSM_ConvertArgumentToMassData(load->argument, out, sizeof(out), &out_size) !=
            CSM_MASSDATA_OK) {
            load->failures++;
            break;
        }
    }
    THREAD_RETURN_VALUE;
}

static char g_exit_load_argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
static long g_exit_load_ready;

static long read_exit_load_ready(void)
{
#if defined(_WIN32)
    return InterlockedCompareExchange(&g_exit_load_ready, 0, 0);
#else
    return __atomic_load_n(&g_exit_load_ready, __ATOMIC_ACQUIRE);
#endif
}

static THREAD_RETURN exit_load_reader(void *opaque)
{
    unsigned char out[256];
    size_t out_size = 0;
    (void)opaque;
#if defined(_WIN32)
    InterlockedIncrement(&g_exit_load_ready);
#else
    __atomic_add_fetch(&g_exit_load_ready, 1, __ATOMIC_ACQ_REL);
#endif
    for (;;) {
        out_size = 0;
        (void)CSM_ConvertArgumentToMassData(g_exit_load_argument, out, sizeof(out), &out_size);
    }
    THREAD_RETURN_VALUE;
}

static int run_exit_load(int threads)
{
    unsigned char payload[64];
    worker_thread_t handles[MAX_THREADS];
    int index;
    if (threads < 1 || threads > MAX_THREADS) {
        return 2;
    }
    memset(payload, 0x6C, sizeof(payload));
    if (CSM_ConvertMassDataToArgument(payload, sizeof(payload), g_exit_load_argument,
                                      sizeof(g_exit_load_argument)) != CSM_MASSDATA_OK) {
        return 3;
    }
    g_exit_load_ready = 0;
    for (index = 0; index < threads; index++) {
#if defined(_WIN32)
        handles[index] = CreateThread(NULL, 0, exit_load_reader, NULL, 0, NULL);
        if (handles[index] == NULL) {
            return 4;
        }
#else
        if (pthread_create(&handles[index], NULL, exit_load_reader, NULL) != 0) {
            return 4;
        }
#endif
    }
    while (read_exit_load_ready() < (long)threads) {
        sleep_ms(1u);
    }
    sleep_ms(20u);
    exit(0);
}

static int write_text(const char *path, const char *text)
{
    char tmp[1100];
    FILE *f;
    if (snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= (int)sizeof(tmp)) {
        return 0;
    }
    f = fopen(tmp, "wb");
    if (f == NULL) {
        return 0;
    }
    fputs(text, f);
    if (fclose(f) != 0) {
        return 0;
    }
#if defined(_WIN32)
    remove(path);
#endif
    return rename(tmp, path) == 0;
}

static int run_load(const char *dir, double seconds, int threads)
{
    load_t load;
    worker_thread_t handles[MAX_THREADS];
    unsigned char payload[256];
    char path[1024];
    int i;
    memset(&load, 0, sizeof(load));
    memset(payload, 0x5A, sizeof(payload));
    if (threads < 1 || threads > MAX_THREADS) {
        return 2;
    }
    if (CSM_ConvertMassDataToArgument(payload, sizeof(payload), load.argument,
                                      sizeof(load.argument)) != CSM_MASSDATA_OK) {
        return 3;
    }
    load.deadline = now_seconds() + seconds;
    for (i = 0; i < threads; i++) {
#if defined(_WIN32)
        handles[i] = CreateThread(NULL, 0, reader_loop, &load, 0, NULL);
        if (handles[i] == NULL) {
            return 4;
        }
#else
        if (pthread_create(&handles[i], NULL, reader_loop, &load) != 0) {
            return 4;
        }
#endif
    }
    snprintf(path, sizeof(path), "%s/load.ready", dir);
    if (!write_text(path, load.argument)) {
        return 5;
    }
    for (i = 0; i < threads; i++) {
#if defined(_WIN32)
        WaitForSingleObject(handles[i], INFINITE);
        CloseHandle(handles[i]);
#else
        pthread_join(handles[i], NULL);
#endif
    }
    return load.failures == 0 ? 0 : 6;
}

static int run_once(void)
{
    unsigned char payload[64];
    unsigned char out[64];
    char argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    size_t out_size = 0;
    csm_massdata_status_t st;
    memset(payload, 0x33, sizeof(payload));
    st = CSM_ConvertMassDataToArgument(payload, sizeof(payload), argument, sizeof(argument));
    if (st != CSM_MASSDATA_OK) {
        fprintf(stderr, "write status %d\n", (int)st);
        return 10;
    }
    st = CSM_ConvertArgumentToMassData(argument, out, sizeof(out), &out_size);
    if (st != CSM_MASSDATA_OK || out_size != sizeof(out) || memcmp(out, payload, sizeof(out)) != 0) {
        fprintf(stderr, "read status %d\n", (int)st);
        return 11;
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 5 && strcmp(argv[1], "load") == 0) {
        return run_load(argv[2], atof(argv[3]), atoi(argv[4]));
    }
    if (argc == 3 && strcmp(argv[1], "exit-load") == 0) {
        return run_exit_load(atoi(argv[2]));
    }
    if (argc == 2 && strcmp(argv[1], "once") == 0) {
        return run_once();
    }
    fprintf(stderr, "usage: %s load <dir> <seconds> <threads> | exit-load <threads> | once\n",
            argv[0]);
    return 2;
}
