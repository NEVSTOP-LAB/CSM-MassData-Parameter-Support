#include "posix_feature.h"
#include "csm_massdata.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <process.h>
#include <windows.h>
#define getpid _getpid
static double now_seconds(void)
{
    LARGE_INTEGER frequency;
    LARGE_INTEGER counter;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&counter);
    return (double)counter.QuadPart / (double)frequency.QuadPart;
}
#else
#include <time.h>
#include <unistd.h>
static double now_seconds(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}
#endif

typedef struct bench_case_s {
    size_t size;
    size_t count;
} bench_case_t;

static int run_case(const bench_case_t *c)
{
    unsigned char *data = (unsigned char *)malloc(c->size);
    unsigned char *out = (unsigned char *)malloc(c->size);
    char argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    size_t capacity = c->size * 2u;
    size_t i;
    double begin;
    double elapsed;
    size_t out_size = 0;

    if (data == NULL || out == NULL) {
        free(data);
        free(out);
        return 1;
    }
    for (i = 0; i < c->size; i++) {
        data[i] = (unsigned char)((i * 17u + 5u) & 0xFFu);
    }
    if (capacity < 64u * 1024u) {
        capacity = 64u * 1024u;
    }
    if (CSM_ConfigMassDataParameterCacheSize(capacity, 0) != CSM_MASSDATA_OK) {
        fprintf(stderr, "config failed for size %zu\n", c->size);
        free(data);
        free(out);
        return 1;
    }
    for (i = 0; i < 10u; i++) {
        if (CSM_ConvertMassDataToArgument(data, c->size, argument, sizeof(argument)) !=
            CSM_MASSDATA_OK) {
            fprintf(stderr, "warmup write failed\n");
            free(data);
            free(out);
            return 1;
        }
    }

    begin = now_seconds();
    for (i = 0; i < c->count; i++) {
        if (CSM_ConvertMassDataToArgument(data, c->size, argument, sizeof(argument)) !=
            CSM_MASSDATA_OK) {
            fprintf(stderr, "write failed at %zu\n", i);
            free(data);
            free(out);
            return 1;
        }
    }
    elapsed = now_seconds() - begin;
    printf("%zu,write,%zu,%.6f,%.2f,%.1f\n", c->size, c->count, elapsed,
           ((double)c->size * (double)c->count) / (1024.0 * 1024.0) / elapsed,
           elapsed * 1e9 / (double)c->count);

    if (CSM_ConfigMassDataParameterCacheSize(capacity, 0) != CSM_MASSDATA_OK ||
        CSM_ConvertMassDataToArgument(data, c->size, argument, sizeof(argument)) !=
            CSM_MASSDATA_OK) {
        fprintf(stderr, "read setup failed\n");
        free(data);
        free(out);
        return 1;
    }
    for (i = 0; i < 10u; i++) {
        if (CSM_ConvertArgumentToMassData(argument, out, c->size, &out_size) !=
            CSM_MASSDATA_OK) {
            fprintf(stderr, "warmup read failed\n");
            free(data);
            free(out);
            return 1;
        }
    }
    begin = now_seconds();
    for (i = 0; i < c->count; i++) {
        if (CSM_ConvertArgumentToMassData(argument, out, c->size, &out_size) !=
            CSM_MASSDATA_OK) {
            fprintf(stderr, "read failed at %zu\n", i);
            free(data);
            free(out);
            return 1;
        }
    }
    elapsed = now_seconds() - begin;
    if (out_size != c->size || memcmp(data, out, c->size) != 0) {
        fprintf(stderr, "read mismatch\n");
        free(data);
        free(out);
        return 1;
    }
    printf("%zu,read,%zu,%.6f,%.2f,%.1f\n", c->size, c->count, elapsed,
           ((double)c->size * (double)c->count) / (1024.0 * 1024.0) / elapsed,
           elapsed * 1e9 / (double)c->count);
    free(data);
    free(out);
    return 0;
}

int main(void)
{
    static const bench_case_t cases[] = {
        {64u, 20000u},
        {4096u, 20000u},
        {65536u, 2000u},
        {1024u * 1024u, 200u},
        {16u * 1024u * 1024u, 20u},
    };
    char name[64];
    size_t i;
    snprintf(name, sizeof(name), "bench-core-%ld", (long)getpid());
#if defined(_WIN32)
    _putenv_s("CSM_MASSDATA_ARENA", name);
#else
    setenv("CSM_MASSDATA_ARENA", name, 1);
#endif
    printf("size,operation,calls,seconds,MiB/s,ns_per_call\n");
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        if (run_case(&cases[i]) != 0) {
            return 1;
        }
    }
    return 0;
}
