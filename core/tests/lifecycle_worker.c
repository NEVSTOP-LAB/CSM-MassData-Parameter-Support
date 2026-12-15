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
    if (argc == 2 && strcmp(argv[1], "once") == 0) {
        return run_once();
    }
    fprintf(stderr, "usage: %s load <dir> <seconds> <threads> | once\n", argv[0]);
    return 2;
}
