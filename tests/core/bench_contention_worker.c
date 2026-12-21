#include "posix_feature.h"
#include "csm_massdata.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__linux__)
#include <sys/resource.h>
#endif

#if defined(_WIN32)
#include <process.h>
#include <windows.h>
#define get_process_id _getpid
static void sleep_ms(unsigned ms)
{
    Sleep((DWORD)ms);
}
static uint64_t now_ns(void)
{
    static LARGE_INTEGER frequency;
    LARGE_INTEGER counter;
    if (frequency.QuadPart == 0) {
        QueryPerformanceFrequency(&frequency);
    }
    QueryPerformanceCounter(&counter);
    return (uint64_t)((long double)counter.QuadPart * 1000000000.0L /
                      (long double)frequency.QuadPart);
}
#else
#include <time.h>
#include <unistd.h>
#define get_process_id getpid
static void sleep_ms(unsigned ms)
{
    struct timespec req;
    req.tv_sec = (time_t)(ms / 1000u);
    req.tv_nsec = (long)(ms % 1000u) * 1000000L;
    (void)nanosleep(&req, NULL);
}
static uint64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
#endif

#define TARGET_SEED 0x5Au
#define MAX_PATH_LEN 1200

static int file_exists(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f != NULL) {
        fclose(f);
        return 1;
    }
    return 0;
}

static int write_text_file(const char *path, const char *text)
{
    char tmp[MAX_PATH_LEN];
    FILE *f;
    size_t len = strlen(text);
    if (snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= (int)sizeof(tmp)) {
        return 0;
    }
    f = fopen(tmp, "wb");
    if (f == NULL) {
        return 0;
    }
    if (fwrite(text, 1, len, f) != len) {
        fclose(f);
        return 0;
    }
    if (fclose(f) != 0) {
        return 0;
    }
#if defined(_WIN32)
    remove(path);
#endif
    return rename(tmp, path) == 0;
}

static int read_text_file(const char *path, char *out, size_t cap)
{
    FILE *f;
    size_t n;
    if (cap == 0u) {
        return 0;
    }
    f = fopen(path, "rb");
    if (f == NULL) {
        return 0;
    }
    n = fread(out, 1, cap - 1u, f);
    if (ferror(f)) {
        fclose(f);
        return 0;
    }
    fclose(f);
    while (n > 0u && (out[n - 1u] == '\n' || out[n - 1u] == '\r')) {
        n--;
    }
    out[n] = '\0';
    return n > 0u;
}

static int wait_file(const char *path, unsigned timeout_ms)
{
    unsigned waited = 0;
    while (!file_exists(path)) {
        if (waited >= timeout_ms) {
            return 0;
        }
        sleep_ms(10);
        waited += 10;
    }
    return 1;
}

static int path_join(char *out, size_t cap, const char *dir, const char *name)
{
    int written = snprintf(out, cap, "%s/%s", dir, name);
    return written > 0 && (size_t)written < cap;
}

static int parse_u64(const char *text, uint64_t *out)
{
    char *end = NULL;
    unsigned long long value;
    if (text == NULL || *text == '\0' || text[0] == '-') {
        return 0;
    }
#if defined(_WIN32)
    value = _strtoui64(text, &end, 10);
#else
    value = strtoull(text, &end, 10);
#endif
    if (end == text || *end != '\0') {
        return 0;
    }
    *out = (uint64_t)value;
    return 1;
}

static void fill_pattern(unsigned char *data, size_t size, unsigned seed)
{
    size_t i;
    for (i = 0; i < size; i++) {
        data[i] = (unsigned char)((i * 37u + seed) & 0xFFu);
    }
}

static int write_ready_and_wait_for(const char *dir, const char *gate)
{
    char name[64];
    char path[MAX_PATH_LEN];
    char go_path[MAX_PATH_LEN];
    snprintf(name, sizeof(name), "ready.%ld", (long)get_process_id());
    if (!path_join(path, sizeof(path), dir, name) ||
        !write_text_file(path, "ready")) {
        return 0;
    }
    if (!path_join(go_path, sizeof(go_path), dir, gate)) {
        return 0;
    }
    return wait_file(go_path, 60000u);
}

static int write_ready_and_wait(const char *dir)
{
    return write_ready_and_wait_for(dir, "go");
}

static int write_latencies(const char *path, const uint64_t *values, size_t count)
{
    FILE *f = fopen(path, "wb");
    size_t i;
    if (f == NULL) {
        return 0;
    }
    for (i = 0; i < count; i++) {
        if (fprintf(f, "%llu\n", (unsigned long long)values[i]) < 0) {
            fclose(f);
            return 0;
        }
    }
    return fclose(f) == 0;
}

#if defined(__linux__)
typedef struct scheduler_snapshot_s {
    unsigned long long running_ns;
    unsigned long long waiting_ns;
    unsigned long long timeslices;
    long voluntary;
    long involuntary;
} scheduler_snapshot_t;

static int scheduler_snapshot(scheduler_snapshot_t *snapshot)
{
    struct rusage usage;
    FILE *file = fopen("/proc/self/schedstat", "rb");
    int fields;
    if (file == NULL) return 0;
    fields = fscanf(file, "%llu %llu %llu", &snapshot->running_ns,
                    &snapshot->waiting_ns, &snapshot->timeslices);
    fclose(file);
    if (fields != 3 || getrusage(RUSAGE_SELF, &usage) != 0) return 0;
    snapshot->voluntary = usage.ru_nvcsw;
    snapshot->involuntary = usage.ru_nivcsw;
    return 1;
}

static void write_scheduler_stats(const char *outfile, const scheduler_snapshot_t *before)
{
    scheduler_snapshot_t after;
    char path[MAX_PATH_LEN];
    char result[256];
    if (!scheduler_snapshot(&after) ||
        snprintf(path, sizeof(path), "%s.sched", outfile) >= (int)sizeof(path)) return;
    snprintf(result, sizeof(result), "%llu,%llu,%llu,%ld,%ld\n",
             after.running_ns - before->running_ns, after.waiting_ns - before->waiting_ns,
             after.timeslices - before->timeslices, after.voluntary - before->voluntary,
             after.involuntary - before->involuntary);
    (void)write_text_file(path, result);
}
#endif

static int run_init(const char *dir, const char *capacity_text, const char *size_text)
{
    uint64_t capacity;
    uint64_t size_u;
    unsigned char *target;
    char argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    char path[MAX_PATH_LEN];
    csm_massdata_status_t st;
    int ok;

    if (!parse_u64(capacity_text, &capacity) || !parse_u64(size_text, &size_u) ||
        capacity == 0u || capacity > 0x7FFFFFFFull || size_u == 0u) {
        fprintf(stderr, "init: invalid arguments\n");
        return 2;
    }
    target = (unsigned char *)malloc((size_t)size_u);
    if (target == NULL) {
        fprintf(stderr, "init: out of memory\n");
        return 3;
    }
    fill_pattern(target, (size_t)size_u, TARGET_SEED);
    st = CSM_ConfigMassDataParameterCacheSize((int32_t)capacity, 1);
    if (st != CSM_MASSDATA_OK) {
        fprintf(stderr, "init: config failed: %d\n", (int)st);
        free(target);
        return 4;
    }
    st = CSM_ConvertMassDataToArgument(target, (size_t)size_u, argument,
                                       sizeof(argument));
    if (st != CSM_MASSDATA_OK) {
        fprintf(stderr, "init: target write failed: %d\n", (int)st);
        free(target);
        return 5;
    }
    if (!path_join(path, sizeof(path), dir, "target.arg") ||
        !write_text_file(path, argument)) {
        fprintf(stderr, "init: cannot write target argument\n");
        free(target);
        return 6;
    }
    if (!path_join(path, sizeof(path), dir, "stop")) {
        free(target);
        return 7;
    }
    ok = wait_file(path, 300000u);
    free(target);
    return ok ? 0 : 8;
}

static int run_writer(const char *dir, const char *size_text, const char *calls_text,
                      const char *warmup_text, const char *outfile)
{
    uint64_t size_u;
    uint64_t calls_u;
    uint64_t warmup_u;
    unsigned char *payload;
    char argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    uint64_t *samples;
    size_t i;
    csm_massdata_status_t st;
#if defined(__linux__)
    scheduler_snapshot_t scheduler_before;
    int scheduler_available;
#endif

    if (!parse_u64(size_text, &size_u) || !parse_u64(calls_text, &calls_u) ||
        !parse_u64(warmup_text, &warmup_u) || size_u == 0u || calls_u == 0u ||
        warmup_u > 100000000ull || calls_u > 100000000ull ||
        calls_u > (uint64_t)(((size_t)-1) / sizeof(uint64_t))) {
        fprintf(stderr, "writer: invalid arguments\n");
        return 2;
    }
    payload = (unsigned char *)malloc((size_t)size_u);
    samples = (uint64_t *)malloc((size_t)calls_u * sizeof(uint64_t));
    if (payload == NULL || samples == NULL) {
        fprintf(stderr, "writer: out of memory\n");
        free(payload);
        free(samples);
        return 3;
    }
    fill_pattern(payload, (size_t)size_u, (unsigned)get_process_id() ^ 0x9E3779B9u);
    for (i = 0; i < (size_t)warmup_u; i++) {
        st = CSM_ConvertMassDataToArgument(payload, (size_t)size_u, argument,
                                           sizeof(argument));
        if (st != CSM_MASSDATA_OK) {
            fprintf(stderr, "writer: warmup failed: %d\n", (int)st);
            free(payload);
            free(samples);
            return 4;
        }
    }
    if (!write_ready_and_wait(dir)) {
        fprintf(stderr, "writer: barrier failed\n");
        free(payload);
        free(samples);
        return 5;
    }
#if defined(__linux__)
    scheduler_available = scheduler_snapshot(&scheduler_before);
#endif
    for (i = 0; i < (size_t)calls_u; i++) {
        uint64_t begin = now_ns();
        st = CSM_ConvertMassDataToArgument(payload, (size_t)size_u, argument,
                                           sizeof(argument));
        samples[i] = now_ns() - begin;
        if (st != CSM_MASSDATA_OK) {
            fprintf(stderr, "writer: call failed at %zu: %d\n", i, (int)st);
            free(payload);
            free(samples);
            return 6;
        }
    }
#if defined(__linux__)
    if (scheduler_available) write_scheduler_stats(outfile, &scheduler_before);
#endif
    if (!write_latencies(outfile, samples, (size_t)calls_u)) {
        fprintf(stderr, "writer: cannot write latencies\n");
        free(payload);
        free(samples);
        return 7;
    }
    free(payload);
    free(samples);
    return 0;
}

static int run_reader(const char *dir, const char *size_text, const char *calls_text,
                      const char *warmup_text, const char *outfile)
{
    uint64_t size_u;
    uint64_t calls_u;
    uint64_t warmup_u;
    unsigned char *expected;
    unsigned char *out;
    char argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    char path[MAX_PATH_LEN];
    uint64_t *samples;
    size_t out_size = 0;
    size_t i;
    csm_massdata_status_t st;
#if defined(__linux__)
    scheduler_snapshot_t scheduler_before;
    int scheduler_available;
#endif

    if (!parse_u64(size_text, &size_u) || !parse_u64(calls_text, &calls_u) ||
        !parse_u64(warmup_text, &warmup_u) || size_u == 0u || calls_u == 0u ||
        warmup_u > 100000000ull || calls_u > 100000000ull ||
        calls_u > (uint64_t)(((size_t)-1) / sizeof(uint64_t))) {
        fprintf(stderr, "reader: invalid arguments\n");
        return 2;
    }
    if (!path_join(path, sizeof(path), dir, "target.arg") ||
        !read_text_file(path, argument, sizeof(argument))) {
        fprintf(stderr, "reader: cannot read target argument\n");
        return 3;
    }
    expected = (unsigned char *)malloc((size_t)size_u);
    out = (unsigned char *)malloc((size_t)size_u);
    samples = (uint64_t *)malloc((size_t)calls_u * sizeof(uint64_t));
    if (expected == NULL || out == NULL || samples == NULL) {
        fprintf(stderr, "reader: out of memory\n");
        free(expected);
        free(out);
        free(samples);
        return 4;
    }
    fill_pattern(expected, (size_t)size_u, TARGET_SEED);
    for (i = 0; i < (size_t)warmup_u; i++) {
        st = CSM_ConvertArgumentToMassData(argument, out, (size_t)size_u, &out_size);
        if (st != CSM_MASSDATA_OK || out_size != (size_t)size_u ||
            memcmp(out, expected, (size_t)size_u) != 0) {
            fprintf(stderr, "reader: warmup failed: %d\n", (int)st);
            free(expected);
            free(out);
            free(samples);
            return 5;
        }
    }
    if (!write_ready_and_wait(dir)) {
        fprintf(stderr, "reader: barrier failed\n");
        free(expected);
        free(out);
        free(samples);
        return 6;
    }
#if defined(__linux__)
    scheduler_available = scheduler_snapshot(&scheduler_before);
#endif
    for (i = 0; i < (size_t)calls_u; i++) {
        uint64_t begin = now_ns();
        st = CSM_ConvertArgumentToMassData(argument, out, (size_t)size_u, &out_size);
        samples[i] = now_ns() - begin;
        if (st != CSM_MASSDATA_OK || out_size != (size_t)size_u ||
            memcmp(out, expected, (size_t)size_u) != 0) {
            fprintf(stderr, "reader: call failed at %zu: %d\n", i, (int)st);
            free(expected);
            free(out);
            free(samples);
            return 7;
        }
    }
#if defined(__linux__)
    if (scheduler_available) write_scheduler_stats(outfile, &scheduler_before);
#endif
    if (!write_latencies(outfile, samples, (size_t)calls_u)) {
        fprintf(stderr, "reader: cannot write latencies\n");
        free(expected);
        free(out);
        free(samples);
        return 8;
    }
    free(expected);
    free(out);
    free(samples);
    return 0;
}

static int run_simulator(const char *dir, const char *count_text, const char *outfile)
{
    uint64_t count;
    uint64_t calls = 0;
    uint64_t begin;
    uint64_t elapsed;
    size_t size;
    size_t expected_size;
    unsigned char *output;
    unsigned char *expected;
    char argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    char stop_path[MAX_PATH_LEN];
    char started_path[MAX_PATH_LEN];
    char started_name[64];
    char result[128];
    int ok = 0;

    snprintf(started_name, sizeof(started_name), "started.%ld", (long)get_process_id());
    if (!parse_u64(count_text, &count) || count == 0u || count > 1000000u ||
        !path_join(stop_path, sizeof(stop_path), dir, "simulation.stop") ||
        !path_join(started_path, sizeof(started_path), dir, started_name)) {
        return 2;
    }
    expected_size = 4u + (size_t)count * 8u;
    output = (unsigned char *)malloc(expected_size);
    expected = (unsigned char *)malloc(expected_size);
    if (output == NULL || expected == NULL) {
        free(output);
        free(expected);
        return 3;
    }
    snprintf(argument, sizeof(argument),
             "<MassData>Sim:Sine;DT:1D DBL;Cnt:%llu;Freq:10;SR:1000",
             (unsigned long long)count);
    if (CSM_ConvertArgumentToMassData(argument, expected, expected_size, &size) !=
            CSM_MASSDATA_OK || size != expected_size ||
        !write_ready_and_wait_for(dir, "simulation.go")) {
        goto cleanup;
    }
    begin = now_ns();
    do {
        unsigned batch;
        for (batch = 0; batch < 32u; ++batch) {
            if (CSM_ConvertArgumentToMassData(argument, output, expected_size, &size) !=
                    CSM_MASSDATA_OK || size != expected_size) {
                goto cleanup;
            }
            ++calls;
        }
        if (calls == 32u && !write_text_file(started_path, "started")) {
            goto cleanup;
        }
    } while (!file_exists(stop_path));
    elapsed = now_ns() - begin;
    if (memcmp(output, expected, expected_size) != 0 || elapsed == 0u) {
        goto cleanup;
    }
    snprintf(result, sizeof(result), "%llu,%llu\n",
             (unsigned long long)calls, (unsigned long long)elapsed);
    ok = write_text_file(outfile, result);
cleanup:
    free(output);
    free(expected);
    return ok ? 0 : 4;
}

int main(int argc, char **argv)
{
    if (argc == 5 && strcmp(argv[1], "init") == 0) {
        return run_init(argv[2], argv[3], argv[4]);
    }
    if (argc == 7 && strcmp(argv[1], "writer") == 0) {
        return run_writer(argv[2], argv[3], argv[4], argv[5], argv[6]);
    }
    if (argc == 7 && strcmp(argv[1], "reader") == 0) {
        return run_reader(argv[2], argv[3], argv[4], argv[5], argv[6]);
    }
    if (argc == 5 && strcmp(argv[1], "simulator") == 0) {
        return run_simulator(argv[2], argv[3], argv[4]);
    }
    fprintf(stderr,
            "usage: %s init <dir> <capacity> <size>\n"
            "       %s writer <dir> <size> <calls> <warmup> <outfile>\n"
            "       %s reader <dir> <size> <calls> <warmup> <outfile>\n"
            "       %s simulator <dir> <count> <outfile>\n",
            argv[0], argv[0], argv[0], argv[0]);
    return 2;
}
