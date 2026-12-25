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
#define set_env(name, value) _putenv_s(name, value)
#define THREAD_RETURN DWORD WINAPI
#define THREAD_ARG LPVOID
#define THREAD_RETURN_VALUE return 0
typedef HANDLE core_thread_t;
typedef DWORD (WINAPI *core_thread_entry_t)(LPVOID);
#else
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#define set_env(name, value) setenv(name, value, 1)
#define THREAD_RETURN void *
#define THREAD_ARG void *
#define THREAD_RETURN_VALUE return NULL
typedef pthread_t core_thread_t;
typedef void *(*core_thread_entry_t)(void *);
#endif

#if defined(_WIN32)
typedef LONG test_atomic_t;
static void test_atomic_store(test_atomic_t *value, LONG next)
{
    InterlockedExchange(value, next);
}
static LONG test_atomic_load(const test_atomic_t *value)
{
    return InterlockedCompareExchange((volatile LONG *)value, 0, 0);
}
static LONG test_atomic_increment(test_atomic_t *value)
{
    return InterlockedIncrement(value);
}
static void test_sleep_ms(unsigned ms)
{
    Sleep((DWORD)ms);
}
static double test_now_seconds(void)
{
    LARGE_INTEGER frequency;
    LARGE_INTEGER counter;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&counter);
    return (double)counter.QuadPart / (double)frequency.QuadPart;
}
#else
typedef int test_atomic_t;
static void test_atomic_store(test_atomic_t *value, int next)
{
    __atomic_store_n(value, next, __ATOMIC_RELEASE);
}
static int test_atomic_load(const test_atomic_t *value)
{
    return __atomic_load_n(value, __ATOMIC_ACQUIRE);
}
static int test_atomic_increment(test_atomic_t *value)
{
    return __atomic_add_fetch(value, 1, __ATOMIC_ACQ_REL);
}
static void test_sleep_ms(unsigned ms)
{
    struct timespec request;
    request.tv_sec = (time_t)(ms / 1000u);
    request.tv_nsec = (long)(ms % 1000u) * 1000000L;
    (void)nanosleep(&request, NULL);
}
static double test_now_seconds(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}
#endif

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, \
                    #cond);                                                  \
            return 1;                                                        \
        }                                                                    \
    } while (0)

static int test_roundtrip_and_status(void)
{
    unsigned char payload[300];
    unsigned char out[300];
    char argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    size_t out_size = 0;
    csm_massdata_operation_t read_op;
    csm_massdata_operation_t write_op;
    int32_t cache = 0;
    uint64_t capacity = 0;
    uint64_t generation = 0;
    uint64_t total = 0;
    uint64_t oldest = 0;
    uint64_t instance = 0;
    size_t i;

    for (i = 0; i < sizeof(payload); i++) {
        payload[i] = (unsigned char)(i * 3u + 1u);
    }
    CHECK(CSM_ConfigMassDataParameterCacheSize(4096, 0) == CSM_MASSDATA_OK);
    CHECK(CSM_ConvertMassDataToArgumentWithDataType(payload, sizeof(payload),
                                                    "1D U8", argument,
                                                    sizeof(argument)) == CSM_MASSDATA_OK);
    CHECK(strncmp(argument, "<MassData>Start:", 16) == 0);
    CHECK(strstr(argument, ";DataType:1D U8") != NULL);
    CHECK(CSM_ConvertArgumentToMassData(argument, out, sizeof(out), &out_size) ==
          CSM_MASSDATA_OK);
    CHECK(out_size == sizeof(payload));
    CHECK(memcmp(payload, out, sizeof(payload)) == 0);
    CHECK(CSM_MassDataParameterStatus(&read_op, &write_op, &cache) == CSM_MASSDATA_OK);
    CHECK(cache == 4096);
    CHECK(write_op.size == sizeof(payload));
    CHECK(read_op.size == sizeof(payload));
    CHECK(write_op.start == read_op.start);
    CHECK(write_op.total == 4096 && read_op.total == 4096);
    CHECK(CSM_MassDataGetArenaInfo(&capacity, &generation, &total, &oldest, &instance) ==
          CSM_MASSDATA_OK);
    CHECK(capacity == 4096);
    CHECK(generation > 0);
    CHECK(total >= sizeof(payload));
    CHECK(oldest <= total);
    CHECK(instance != 0);
    return 0;
}

static int test_wrap_and_overwrite(void)
{
    unsigned char a[100];
    unsigned char b[100];
    unsigned char out[100];
    unsigned char expected[128] = {0};
    char arg_a[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    char arg_b[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    char expected_argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    size_t out_size = 0;
    csm_massdata_operation_t read_op;
    csm_massdata_operation_t write_op;
    int32_t cache = 0;
    uint64_t write_total = 0;
    size_t first_start;
    size_t second_start;
    size_t i;

    for (i = 0; i < sizeof(a); i++) {
        a[i] = (unsigned char)i;
        b[i] = (unsigned char)(255u - i);
    }
    CHECK(CSM_ConfigMassDataParameterCacheSize(128, 0) == CSM_MASSDATA_OK);
    CHECK(CSM_MassDataGetArenaInfo(NULL, NULL, &write_total, NULL, NULL) == CSM_MASSDATA_OK);
    first_start = (size_t)(write_total % sizeof(expected));
    second_start = (first_start + sizeof(a)) % sizeof(expected);
    CHECK(CSM_ConvertMassDataToArgument(a, sizeof(a), arg_a, sizeof(arg_a)) ==
          CSM_MASSDATA_OK);
    CHECK(CSM_ConvertMassDataToArgument(b, sizeof(b), arg_b, sizeof(arg_b)) ==
          CSM_MASSDATA_OK);
    snprintf(expected_argument, sizeof(expected_argument), "<MassData>Start:%zu;Size:100", first_start);
    CHECK(strcmp(arg_a, expected_argument) == 0);
    snprintf(expected_argument, sizeof(expected_argument), "<MassData>Start:%zu;Size:100", second_start);
    CHECK(strcmp(arg_b, expected_argument) == 0);
    for (i = 0; i < sizeof(a); i++) {
        expected[(first_start + i) % sizeof(expected)] = a[i];
    }
    for (i = 0; i < sizeof(b); i++) {
        expected[(second_start + i) % sizeof(expected)] = b[i];
    }
    CHECK(CSM_ConvertArgumentToMassData(arg_a, out, sizeof(out), &out_size) ==
            CSM_MASSDATA_OK);
    for (i = 0; i < sizeof(out); i++) {
        CHECK(out[i] == expected[(first_start + i) % sizeof(expected)]);
    }
    CHECK(CSM_MassDataParameterStatus(&read_op, &write_op, &cache) == CSM_MASSDATA_OK);
    CHECK(read_op.start == (int32_t)first_start && read_op.size == (int32_t)sizeof(a));
    CHECK(write_op.start == (int32_t)second_start && write_op.size == (int32_t)sizeof(b));
    CHECK(read_op.total == 128 && write_op.total == 128 && cache == 128);
    CHECK(CSM_ConvertArgumentToMassData(arg_b, out, sizeof(out), &out_size) ==
          CSM_MASSDATA_OK);
    CHECK(out_size == sizeof(b));
    CHECK(memcmp(out, b, sizeof(b)) == 0);
    return 0;
}

static int test_config_resets(void)
{
    unsigned char data[16];
    char old_arg[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    char new_arg[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    unsigned char out[16];
    size_t out_size = 0;
    size_t i;

    for (i = 0; i < sizeof(data); i++) {
        data[i] = (unsigned char)(i + 7u);
    }
    CHECK(CSM_ConfigMassDataParameterCacheSize(1024, 0) == CSM_MASSDATA_OK);
    CHECK(CSM_ConvertMassDataToArgument(data, sizeof(data), old_arg, sizeof(old_arg)) ==
          CSM_MASSDATA_OK);
    CHECK(CSM_ConfigMassDataParameterCacheSize(2048, 0) == CSM_MASSDATA_OK);
    CHECK(CSM_ConvertArgumentToMassData(old_arg, out, sizeof(out), &out_size) ==
          CSM_MASSDATA_OK);
    for (i = 0; i < sizeof(out); i++) {
        CHECK(out[i] == 0);
    }
    CHECK(CSM_ConvertMassDataToArgument(data, sizeof(data), new_arg, sizeof(new_arg)) ==
          CSM_MASSDATA_OK);
    CHECK(CSM_ConvertArgumentToMassData(new_arg, out, sizeof(out), &out_size) ==
          CSM_MASSDATA_OK);
    CHECK(CSM_ConvertArgumentToMassData(old_arg, out, sizeof(out), &out_size) ==
            CSM_MASSDATA_OK);
    return 0;
}

static int test_same_capacity_preserves_data(void)
{
    unsigned char payload[32];
    unsigned char out[32];
    char argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    size_t out_size = 0;
    size_t i;
    for (i = 0; i < sizeof(payload); i++) {
        payload[i] = (unsigned char)(i * 11u + 3u);
    }
    CHECK(CSM_ConfigMassDataParameterCacheSize(1024, 0) == CSM_MASSDATA_OK);
    CHECK(CSM_ConvertMassDataToArgument(payload, sizeof(payload), argument,
                                        sizeof(argument)) == CSM_MASSDATA_OK);
    CHECK(CSM_ConfigMassDataParameterCacheSize(1024, 0) == CSM_MASSDATA_OK);
    CHECK(CSM_ConvertArgumentToMassData(argument, out, sizeof(out), &out_size) ==
          CSM_MASSDATA_OK);
    CHECK(out_size == sizeof(payload));
    CHECK(memcmp(out, payload, sizeof(payload)) == 0);
    return 0;
}

static int test_config_reset_same_capacity(void)
{
    unsigned char payload[32];
    unsigned char out[32];
    char argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    csm_massdata_operation_t read_op;
    csm_massdata_operation_t write_op;
    size_t out_size = 0;
    int32_t cache = 0;
    size_t i;

    for (i = 0; i < sizeof(payload); i++) {
        payload[i] = (unsigned char)(i * 13u + 5u);
    }
    CHECK(CSM_ConfigMassDataParameterCacheSize(1024, 1) == CSM_MASSDATA_OK);
    CHECK(CSM_ConvertMassDataToArgument(payload, sizeof(payload), argument,
                                        sizeof(argument)) == CSM_MASSDATA_OK);
    CHECK(strstr(argument, "Start:0;Size:32") != NULL);
    CHECK(CSM_ConvertArgumentToMassData(argument, out, sizeof(out), &out_size) ==
          CSM_MASSDATA_OK);
    CHECK(out_size == sizeof(payload));
    CHECK(memcmp(out, payload, sizeof(payload)) == 0);

    CHECK(CSM_ConfigMassDataParameterCacheSize(1024, 0) == CSM_MASSDATA_OK);
    CHECK(CSM_ConvertArgumentToMassData(argument, out, sizeof(out), &out_size) ==
          CSM_MASSDATA_OK);
    CHECK(out_size == sizeof(payload));
    CHECK(memcmp(out, payload, sizeof(payload)) == 0);

    CHECK(CSM_ConfigMassDataParameterCacheSize(1024, 1) == CSM_MASSDATA_OK);
    CHECK(CSM_MassDataParameterStatus(&read_op, &write_op, &cache) == CSM_MASSDATA_OK);
    CHECK(cache == 1024);
    CHECK(read_op.start == 0 && read_op.size == 0 && read_op.total == 1024);
    CHECK(write_op.start == 0 && write_op.size == 0 && write_op.total == 1024);
    CHECK(CSM_ConvertArgumentToMassData(argument, out, sizeof(out), &out_size) ==
          CSM_MASSDATA_OK);
    CHECK(out_size == sizeof(out));
    for (i = 0; i < sizeof(out); i++) {
        CHECK(out[i] == 0);
    }
    CHECK(CSM_ConvertMassDataToArgument(payload, sizeof(payload), argument,
                                        sizeof(argument)) == CSM_MASSDATA_OK);
    CHECK(strstr(argument, "Start:0;Size:32") != NULL);
    return 0;
}

typedef struct concurrent_test_s {
    char argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    unsigned char expected[64];
#if defined(_WIN32)
    volatile LONG failed;
#else
    int failed;
#endif
} concurrent_test_t;

static void mark_thread_failure(concurrent_test_t *test)
{
#if defined(_WIN32)
    InterlockedExchange(&test->failed, 1);
#else
    __atomic_store_n(&test->failed, 1, __ATOMIC_RELAXED);
#endif
}

static int thread_failed(const concurrent_test_t *test)
{
#if defined(_WIN32)
    return InterlockedCompareExchange((volatile LONG *)&test->failed, 0, 0) != 0;
#else
    return __atomic_load_n(&test->failed, __ATOMIC_RELAXED) != 0;
#endif
}

static THREAD_RETURN concurrent_reader(THREAD_ARG opaque)
{
      concurrent_test_t *test = (concurrent_test_t *)opaque;
      unsigned char out[64];
      size_t out_size;
      int i;
      for (i = 0; i < 500; i++) {
            if (CSM_ConvertArgumentToMassData(test->argument, out, sizeof(out), &out_size) !=
                        CSM_MASSDATA_OK ||
                  out_size != sizeof(test->expected) ||
                  memcmp(out, test->expected, sizeof(test->expected)) != 0) {
                  mark_thread_failure(test);
                  break;
            }
      }
      THREAD_RETURN_VALUE;
}

static THREAD_RETURN concurrent_writer(THREAD_ARG opaque)
{
      concurrent_test_t *test = (concurrent_test_t *)opaque;
      unsigned char payload[64];
      char argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
      int i;
      for (i = 0; i < 500; i++) {
            memset(payload, i & 0xFF, sizeof(payload));
            if (CSM_ConvertMassDataToArgument(payload, sizeof(payload), argument,
                                                              sizeof(argument)) != CSM_MASSDATA_OK) {
                  mark_thread_failure(test);
                  break;
            }
      }
      THREAD_RETURN_VALUE;
}

static int start_core_thread(core_thread_t *thread,
                             core_thread_entry_t entry,
                             void *context)
{
#if defined(_WIN32)
    *thread = CreateThread(NULL, 0, entry, context, 0, NULL);
    return *thread != NULL;
#else
    return pthread_create(thread, NULL, entry, context) == 0;
#endif
}

static void join_core_thread(core_thread_t thread)
{
#if defined(_WIN32)
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
#else
    pthread_join(thread, NULL);
#endif
}

static int test_concurrent_reads_and_writes(void)
{
    concurrent_test_t test;
    core_thread_t readers[4];
    core_thread_t writer;
    size_t i;
    for (i = 0; i < sizeof(test.expected); i++) {
        test.expected[i] = (unsigned char)(i * 7u + 1u);
    }
    test.failed = 0;
    CHECK(CSM_ConfigMassDataParameterCacheSize(1024u * 1024u, 0) == CSM_MASSDATA_OK);
    CHECK(CSM_ConvertMassDataToArgument(test.expected, sizeof(test.expected),
                                        test.argument, sizeof(test.argument)) ==
          CSM_MASSDATA_OK);
    CHECK(start_core_thread(&writer, concurrent_writer, &test));
    for (i = 0; i < sizeof(readers) / sizeof(readers[0]); i++) {
        CHECK(start_core_thread(&readers[i], concurrent_reader, &test));
    }
    join_core_thread(writer);
    for (i = 0; i < sizeof(readers) / sizeof(readers[0]); i++) {
        join_core_thread(readers[i]);
    }
    CHECK(!thread_failed(&test));
    return 0;
}

#define FIRST_ATTACH_THREADS 8

typedef struct first_attach_context_s {
    test_atomic_t *start;
    test_atomic_t ready;
    test_atomic_t failed;
    int index;
} first_attach_context_t;

static THREAD_RETURN concurrent_first_attach(THREAD_ARG opaque)
{
    first_attach_context_t *context = (first_attach_context_t *)opaque;
    unsigned char payload[64];
    unsigned char out[64];
    char argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    size_t out_size;
    int iteration;

    memset(payload, (unsigned char)(context->index + 1), sizeof(payload));
    test_atomic_increment(&context->ready);
    while (test_atomic_load(context->start) == 0) {
    }
    for (iteration = 0; iteration < 20; iteration++) {
        out_size = 0;
        if (CSM_ConvertMassDataToArgument(payload, sizeof(payload), argument,
                                          sizeof(argument)) != CSM_MASSDATA_OK ||
            CSM_ConvertArgumentToMassData(argument, out, sizeof(out), &out_size) !=
                CSM_MASSDATA_OK ||
            out_size != sizeof(payload) ||
            memcmp(out, payload, sizeof(payload)) != 0) {
            test_atomic_store(&context->failed, 1);
            break;
        }
    }
    THREAD_RETURN_VALUE;
}

static int test_concurrent_first_attach(void)
{
    first_attach_context_t contexts[FIRST_ATTACH_THREADS];
    core_thread_t threads[FIRST_ATTACH_THREADS];
    test_atomic_t start;
    size_t index;

    start = 0;
    memset(contexts, 0, sizeof(contexts));
    for (index = 0; index < FIRST_ATTACH_THREADS; index++) {
        contexts[index].start = &start;
        contexts[index].index = (int)index;
        CHECK(start_core_thread(&threads[index], concurrent_first_attach, &contexts[index]));
    }
    for (;;) {
        int ready = 1;
        for (index = 0; index < FIRST_ATTACH_THREADS; index++) {
            if (test_atomic_load(&contexts[index].ready) == 0) {
                ready = 0;
                break;
            }
        }
        if (ready) {
            break;
        }
        test_sleep_ms(1u);
    }
    test_atomic_store(&start, 1);
    for (index = 0; index < FIRST_ATTACH_THREADS; index++) {
        join_core_thread(threads[index]);
    }
    for (index = 0; index < FIRST_ATTACH_THREADS; index++) {
        CHECK(test_atomic_load(&contexts[index].failed) == 0);
    }
    return 0;
}

#define PROGRESS_READERS 8

typedef struct progress_context_s {
    test_atomic_t ready;
    test_atomic_t stop;
    test_atomic_t failed;
    char argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    unsigned char expected[64];
} progress_context_t;

typedef struct progress_writer_context_s {
    test_atomic_t done;
    test_atomic_t failed;
} progress_writer_context_t;

static THREAD_RETURN concurrent_progress_reader(THREAD_ARG opaque)
{
    progress_context_t *context = (progress_context_t *)opaque;
    unsigned char out[64];
    size_t out_size;

    test_atomic_increment(&context->ready);
    while (test_atomic_load(&context->stop) == 0) {
        out_size = 0;
        if (CSM_ConvertArgumentToMassData(context->argument, out, sizeof(out), &out_size) !=
                CSM_MASSDATA_OK ||
            out_size != sizeof(context->expected) ||
            memcmp(out, context->expected, sizeof(context->expected)) != 0) {
            test_atomic_store(&context->failed, 1);
            break;
        }
    }
    THREAD_RETURN_VALUE;
}

static THREAD_RETURN concurrent_progress_writer(THREAD_ARG opaque)
{
    progress_writer_context_t *context = (progress_writer_context_t *)opaque;
    unsigned char payload[64];
    char argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    int iteration;

    memset(payload, 0x77, sizeof(payload));
    for (iteration = 0; iteration < 10; iteration++) {
        if (CSM_ConvertMassDataToArgument(payload, sizeof(payload), argument,
                                          sizeof(argument)) != CSM_MASSDATA_OK) {
            test_atomic_store(&context->failed, 1);
            break;
        }
    }
    test_atomic_store(&context->done, 1);
    THREAD_RETURN_VALUE;
}

static int test_local_writer_progress_under_readers(void)
{
    progress_context_t readers_ctx;
    progress_writer_context_t writer_ctx;
    core_thread_t readers[PROGRESS_READERS];
    core_thread_t writer;
    unsigned char payload[64];
    size_t index;
    double deadline;
    int completed = 0;

    memset(&readers_ctx, 0, sizeof(readers_ctx));
    memset(&writer_ctx, 0, sizeof(writer_ctx));
    memset(payload, 0x33, sizeof(payload));
    memcpy(readers_ctx.expected, payload, sizeof(payload));
    CHECK(CSM_ConfigMassDataParameterCacheSize(1024u * 1024u, 1) == CSM_MASSDATA_OK);
    if (CSM_ConvertMassDataToArgument(payload, sizeof(payload), readers_ctx.argument,
                                      sizeof(readers_ctx.argument)) != CSM_MASSDATA_OK) {
        return 1;
    }
    for (index = 0; index < PROGRESS_READERS; index++) {
        CHECK(start_core_thread(&readers[index], concurrent_progress_reader, &readers_ctx));
    }
    for (;;) {
        if (test_atomic_load(&readers_ctx.ready) >= PROGRESS_READERS) {
            break;
        }
        test_sleep_ms(1u);
    }
    CHECK(start_core_thread(&writer, concurrent_progress_writer, &writer_ctx));
    deadline = test_now_seconds() + 10.0;
    while (test_now_seconds() < deadline) {
        if (test_atomic_load(&writer_ctx.done) != 0) {
            completed = 1;
            break;
        }
        test_sleep_ms(1u);
    }
    test_atomic_store(&readers_ctx.stop, 1);
    join_core_thread(writer);
    for (index = 0; index < PROGRESS_READERS; index++) {
        join_core_thread(readers[index]);
    }
    CHECK(completed);
    CHECK(test_atomic_load(&writer_ctx.failed) == 0);
    CHECK(test_atomic_load(&readers_ctx.failed) == 0);
    return 0;
}

static int expect_parse_error(const char *argument)
{
    unsigned char out[8];
    size_t out_size = 0;
    return CSM_ConvertArgumentToMassData(argument, out, sizeof(out), &out_size) ==
           CSM_MASSDATA_ERR_PARSE;
}

static int test_errors_and_empty(void)
{
    char argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    char data_type[CSM_MASSDATA_MAX_DATATYPE_LEN];
    char duplicate[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    char too_long[CSM_MASSDATA_MAX_DATATYPE_LEN + 2u];
            char tiny_argument[2];
    unsigned char data[8];
    unsigned char out[8];
            csm_massdata_operation_t read_op;
            csm_massdata_operation_t write_op;
            csm_massdata_operation_t previous_write;
    size_t out_size = 0;
        int32_t cache = 0;
    size_t i;

    for (i = 0; i < sizeof(data); i++) {
        data[i] = (unsigned char)(i + 1u);
    }
    CHECK(CSM_ConfigMassDataParameterCacheSize(0, 0) == CSM_MASSDATA_ERR_INVALID_ARG);
    CHECK(CSM_ConfigMassDataParameterCacheSize(16, 0) == CSM_MASSDATA_OK);
    CHECK(CSM_ConvertMassDataToArgument(data, sizeof(data), argument, sizeof(argument)) ==
          CSM_MASSDATA_OK);
    CHECK(CSM_MassDataParameterStatus(&read_op, &write_op, &cache) == CSM_MASSDATA_OK);
    previous_write = write_op;
    CHECK(CSM_ConvertMassDataToArgument(data, sizeof(data), tiny_argument,
                                        sizeof(tiny_argument)) ==
          CSM_MASSDATA_ERR_BUFFER_TOO_SMALL);
    CHECK(CSM_MassDataParameterStatus(&read_op, &write_op, &cache) == CSM_MASSDATA_OK);
    CHECK(write_op.start == previous_write.start && write_op.size == previous_write.size);
    CHECK(CSM_ConvertArgumentToMassData(argument, out, 4, &out_size) ==
          CSM_MASSDATA_ERR_BUFFER_TOO_SMALL);
    CHECK(out_size == sizeof(data));
    CHECK(CSM_ConvertArgumentToMassData(argument, out, sizeof(out), &out_size) ==
          CSM_MASSDATA_OK);
    CHECK(memcmp(data, out, sizeof(data)) == 0);
    CHECK(CSM_ConvertArgumentToMassData(argument, NULL, 0, &out_size) ==
          CSM_MASSDATA_ERR_INVALID_ARG);
    CHECK(CSM_ConvertMassDataToArgument(data, 32, argument, sizeof(argument)) ==
          CSM_MASSDATA_ERR_CACHE_TOO_SMALL);
    CHECK(CSM_ConvertMassDataToArgument(data, sizeof(data), NULL, 0) ==
          CSM_MASSDATA_ERR_INVALID_ARG);
    CHECK(CSM_ConvertMassDataToArgumentWithDataType(data, 1, ";bad", argument,
                                                    sizeof(argument)) ==
          CSM_MASSDATA_OK);
    memset(too_long, 'x', sizeof(too_long) - 1u);
    too_long[sizeof(too_long) - 1u] = '\0';
    CHECK(CSM_ConvertMassDataToArgumentWithDataType(data, 1, too_long, argument,
                                                    sizeof(argument)) ==
          CSM_MASSDATA_OK);
    CHECK(CSM_ConvertMassDataToArgument(NULL, 0, argument, sizeof(argument)) ==
          CSM_MASSDATA_OK);
    CHECK(strstr(argument, "Size:0") != NULL);
    CHECK(CSM_ConvertArgumentToMassData(argument, NULL, 0, &out_size) == CSM_MASSDATA_OK);
    CHECK(out_size == 0);
    CHECK(CSM_MassDataDataTypeString(argument, duplicate, sizeof(duplicate),
                                     data_type, sizeof(data_type)) == CSM_MASSDATA_OK);
    CHECK(strcmp(duplicate, argument) == 0);
    CHECK(data_type[0] == '\0');
    CHECK(CSM_MassDataDataTypeString(
              "<MassData>Start:1;Size:2;DataType:1D I32",
              NULL, 0, data_type, sizeof(data_type)) == CSM_MASSDATA_OK);
    CHECK(strcmp(data_type, "1D I32") == 0);
    CHECK(CSM_MassDataDataTypeString("prefix DataType:I32;other", duplicate,
                                     sizeof(duplicate), data_type, sizeof(data_type)) ==
          CSM_MASSDATA_OK);
    CHECK(strcmp(duplicate, "prefix DataType:I32;other") == 0);
    CHECK(strcmp(data_type, "I32") == 0);
    CHECK(CSM_ConvertArgumentToMassData("", NULL, 0, &out_size) == CSM_MASSDATA_OK);
    CHECK(out_size == 0);
    CHECK(expect_parse_error("garbage"));
    CHECK(expect_parse_error("<MassData>Start:abc;Size:1"));
    CHECK(expect_parse_error("<MassData>Start:18446744073709551616;Size:0"));
    return 0;
}

static int test_simulated_explicit_data_type(void)
{
    const char *argument = "<MassData>Sim:Sine;Cnt:2;Freq:0;Off:3";
    const char *labview_argument = "<MassData>Sim:Sine;DataType:1D Double Float;Cnt:2;Freq:0;Off:3";
    unsigned char output[128];
    unsigned char labview_output[128];
    unsigned char is_simulated = 0u;
    size_t size = 0;
    size_t labview_size = 0;

    CHECK(CSM_ConvertArgumentToMassData("<MassData>Sim:Sine;DT:1D DBL;Cnt:2;Freq:0;Off:3",
                                        NULL, 0, &size) == CSM_MASSDATA_ERR_BUFFER_TOO_SMALL);
    CHECK(size == 20u);
    CHECK(CSM_ConvertArgumentToMassData("<MassData>Sim:Sine;DT:1D DBL;Cnt:2;Freq:0;Off:3",
                                        output, sizeof(output), &size) == CSM_MASSDATA_OK && size == 20u);
    CHECK(CSM_MassDataResolveArgument(labview_argument, &labview_size, &is_simulated) == CSM_MASSDATA_OK);
    CHECK(labview_size == size && is_simulated == 1u);
    CHECK(CSM_ConvertArgumentToMassData(labview_argument, labview_output, sizeof(labview_output),
                                        &labview_size) == CSM_MASSDATA_OK);
    CHECK(labview_size == size && memcmp(labview_output, output, size) == 0);
    CHECK(CSM_ConvertArgumentToMassData("<MassData>Sim:Sine;DT:Waveform;Cnt:2;Freq:0;Off:3",
                                        output, sizeof(output), &size) == CSM_MASSDATA_OK && size == 73u);
    CHECK(CSM_ConvertArgumentToMassData("<MassData>Sim:Sine;DT:1D I32;Cnt:2;Freq:0;Off:3",
                                        output, sizeof(output), &size) == CSM_MASSDATA_OK && size == 12u);
    CHECK(CSM_ConvertArgumentToMassData("<MassData>Sim:Sine;DT:unknown;Cnt:2",
                                        output, sizeof(output), &size) == CSM_MASSDATA_ERR_INVALID_ARG);
    CHECK(CSM_ConvertArgumentToMassData("<MassData>Sim:Sine;DT:1D DBL;SR:0;Cnt:2",
                                        output, sizeof(output), &size) == CSM_MASSDATA_ERR_PARSE);
    CHECK(CSM_ConvertArgumentToMassData("<MassData>Sim:Sine;DT:1D DBL;Cnt:1000001",
                                        output, sizeof(output), &size) == CSM_MASSDATA_ERR_PARSE);
    CHECK(CSM_ConvertArgumentToMassData(argument, output, sizeof(output), &size) == CSM_MASSDATA_ERR_PARSE);
    CHECK(CSM_MassDataResolveArgument(argument, &size, NULL) == CSM_MASSDATA_ERR_PARSE);
    return 0;
}

static int test_simulated_reference_dispatch(void)
{
    const char *argument = "<MassData>Sim:Ramp;DataType:1D I32;Cnt:3;Start:1;Inc:2";
    const unsigned char expected[] = {0, 0, 0, 3, 0, 0, 0, 1, 0, 0, 0, 3, 0, 0, 0, 5};
    static const char *const duplicate_types[] = {
        "<MassData>Sim:Ramp;DT:1D I32;DataType:Waveform;Cnt:3;Start:1;Inc:2",
        "<MassData>Sim:Ramp;DataType:1D I32;dt:1D DBL;Cnt:3;Start:1;Inc:2",
        "<MassData>Sim:Ramp;DT:1D I32;DT:1D DBL;Cnt:3;Start:1;Inc:2",
        "<MassData>Sim:Ramp;DataType:1D I32;datatype:1D DBL;Cnt:3;Start:1;Inc:2",
        "<MassData>Sim:Ramp;DataType:1D I32;DT:;Cnt:3;Start:1;Inc:2",
        "<MassData>Sim:Ramp;DT:1D I32;DataType:unrecognized type longer than the type buffer;Cnt:3;Start:1;Inc:2"
    };
    static const struct {
        const char *argument;
        size_t expected_size;
    } size_cases[] = {
        {"<MassData>Sim:Sine;DT:Waveform;Cnt:0", 57u},
        {"<MassData>Sim:Sine;DT:Waveform;Cnt:2", 73u},
        {"<MassData>Sim:Sine;DT:1D DBL;Cnt:2", 20u},
        {"<MassData>Sim:Sine;DataType:1D Double Float", 8004u},
        {"<MassData>Sim:Ramp;DT:1d double float;Cnt:2", 20u},
        {"<MassData>Sim:Ramp;DT:1D SGL;Cnt:3", 16u},
        {"<MassData>Sim:Pulse;DT:1D Boolean;Cnt:0", 4u},
        {"<MassData>Sim:Pulse;DT:1D Boolean;Cnt:6", 10u},
        {"<MassData>Sim:Triangle;DT:Waveform;Cnt:2", 73u},
        {"<MassData>Sim:Square;DT:1D SGL;Cnt:3", 16u},
        {"<MassData>Sim:Sawtooth;DT:1D U16;Cnt:3", 10u},
        {"<MassData>Sim:Noise;DT:1D DBL;Cnt:0;Seed:0", 4u},
        {"<MassData>Sim:Noise;DT:Waveform;Cnt:3;SR:1e-307", 81u},
        {"<MassData>Sim:Ramp;DT:1D I8;Cnt:1000000", 1000004u}
    };
    unsigned char output[sizeof(expected)];
    unsigned char is_simulated = 0u;
    size_t size = 0;
    size_t index;

    for (index = 0; index < sizeof(size_cases) / sizeof(size_cases[0]); ++index) {
        size_t written = 0;
        unsigned char *buffer;
        is_simulated = 0u;
        CHECK(CSM_MassDataResolveArgument(size_cases[index].argument, &size, &is_simulated) == CSM_MASSDATA_OK);
        CHECK(is_simulated == 1u);
        CHECK(size == size_cases[index].expected_size);
        buffer = (unsigned char *)malloc(size);
        CHECK(buffer != NULL);
        CHECK(CSM_ConvertArgumentToMassData(size_cases[index].argument, buffer, size, &written) ==
              CSM_MASSDATA_OK);
        CHECK(written == size);
        free(buffer);
    }

    CHECK(CSM_MassDataResolveArgument(argument, &size, NULL) == CSM_MASSDATA_OK);
    CHECK(size == sizeof(expected));
        memset(output, 0xa5, sizeof(output));
        CHECK(CSM_ConvertArgumentToMassData(argument, output, 1u, &size) ==
            CSM_MASSDATA_ERR_BUFFER_TOO_SMALL && size == sizeof(expected));
        CHECK(output[0] == 0xa5 && output[sizeof(output) - 1u] == 0xa5);
        CHECK(CSM_ConvertArgumentToMassData(argument, NULL, 0u, &size) ==
            CSM_MASSDATA_ERR_BUFFER_TOO_SMALL && size == sizeof(expected));
    CHECK(CSM_ConvertArgumentToMassData(argument, output, sizeof(output), &size) ==
        CSM_MASSDATA_OK);
    CHECK(size == sizeof(expected) && memcmp(output, expected, size) == 0);
    is_simulated = 7u;
    CHECK(CSM_MassDataResolveArgument("<MassData>Sim:Ramp;Cnt:3", &size, &is_simulated) ==
        CSM_MASSDATA_ERR_PARSE);
    CHECK(is_simulated == 7u);
    CHECK(CSM_MassDataResolveArgument("", &size, &is_simulated) == CSM_MASSDATA_OK);
    CHECK(size == 0u && is_simulated == 0u);
        for (index = 0; index < sizeof(duplicate_types) / sizeof(duplicate_types[0]); ++index) {
          CHECK(CSM_MassDataResolveArgument(duplicate_types[index], &size, &is_simulated) == CSM_MASSDATA_OK);
          CHECK(size == sizeof(expected) && is_simulated == 1u);
          CHECK(CSM_ConvertArgumentToMassData(duplicate_types[index], output, sizeof(output), &size) ==
              CSM_MASSDATA_OK);
          CHECK(size == sizeof(expected) && memcmp(output, expected, size) == 0);
        }
        CHECK(CSM_MassDataResolveArgument("<MassData>Sim:Ramp;DT:unknown;DataType:1D I32", &size, NULL) ==
            CSM_MASSDATA_ERR_INVALID_ARG);
        CHECK(CSM_MassDataResolveArgument("<MassData>Sim:Ramp;DT:;DataType:1D I32", &size, NULL) ==
            CSM_MASSDATA_ERR_PARSE);
        CHECK(CSM_MassDataResolveArgument("<MassData>Sim:Ramp;DT:1D I32;Cnt:1;Count:2", &size, NULL) ==
            CSM_MASSDATA_ERR_PARSE);
    return 0;
}

static int test_simulated_numeric_types(void)
{
    static const struct {
        const char *type;
        size_t width;
    } cases[] = {
        {"1D I8", 1u}, {"1D I16", 2u}, {"1D I32", 4u}, {"1D I64", 8u},
        {"1D U8", 1u}, {"1D U16", 2u}, {"1D U32", 4u}, {"1D U64", 8u}
    };
    static const unsigned char expected_sgl[] = {
        0, 0, 0, 3, 0x3f, 0x80, 0, 0, 0x40, 0x40, 0, 0, 0x40, 0xa0, 0, 0
    };
    static const unsigned char expected_i8[] = {0, 0, 0, 4, 0x80, 0xff, 0x7f, 0x7f};
    static const unsigned char expected_u8[] = {0, 0, 0, 4, 0, 0x80, 0xff, 0xff};
    static const unsigned char expected_u64[] = {
        0, 0, 0, 3,
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xfe,
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xfd
    };
    static const unsigned char expected_i64[] = {
        0, 0, 0, 3,
        0x80, 0, 0, 0, 0, 0, 0, 0,
        0x80, 0, 0, 0, 0, 0, 0, 1,
        0x80, 0, 0, 0, 0, 0, 0, 2
    };
    char argument[128];
    unsigned char output[128];
    size_t size;
    size_t index;
    size_t sample;
    size_t byte;
    for (index = 0; index < sizeof(cases) / sizeof(cases[0]); ++index) {
        snprintf(argument, sizeof(argument), "<MassData>Sim:Ramp;DataType:%s;Start:1;Step:2;Cnt:3",
                 cases[index].type);
        CHECK(CSM_MassDataResolveArgument(argument, &size, NULL) == CSM_MASSDATA_OK);
        CHECK(size == 4u + 3u * cases[index].width);
        CHECK(CSM_ConvertArgumentToMassData(argument, output, sizeof(output), &size) == CSM_MASSDATA_OK);
        CHECK(output[0] == 0 && output[1] == 0 && output[2] == 0 && output[3] == 3);
        for (sample = 0; sample < 3u; ++sample) {
            for (byte = 0; byte + 1u < cases[index].width; ++byte)
                CHECK(output[4u + sample * cases[index].width + byte] == 0);
            CHECK(output[4u + (sample + 1u) * cases[index].width - 1u] == 1u + 2u * sample);
        }
        snprintf(argument, sizeof(argument), "<MassData>Sim:Pulse;DT:%s;Cnt:3;Per:2;Hi:1",
                 cases[index].type);
        CHECK(CSM_MassDataResolveArgument(argument, &size, NULL) == CSM_MASSDATA_OK);
        CHECK(size == 4u + 3u * cases[index].width);
        CHECK(CSM_ConvertArgumentToMassData(argument, output, size, &size) == CSM_MASSDATA_OK);
        CHECK(output[0] == 0 && output[1] == 0 && output[2] == 0 && output[3] == 3);
        for (sample = 0; sample < 3u; ++sample) {
            for (byte = 0; byte + 1u < cases[index].width; ++byte)
                CHECK(output[4u + sample * cases[index].width + byte] == 0);
            CHECK(output[4u + (sample + 1u) * cases[index].width - 1u] == (sample % 2u == 0u));
        }
    }
    CHECK(CSM_ConvertArgumentToMassData("<MassData>Sim:Ramp;DT:1D SGL;Start:1;Step:2;Cnt:3",
                                        output, sizeof(output), &size) == CSM_MASSDATA_OK);
    CHECK(size == sizeof(expected_sgl) && memcmp(output, expected_sgl, size) == 0);
    CHECK(CSM_ConvertArgumentToMassData("<MassData>Sim:Ramp;DT:1D I8;Start:-129.5;Step:129;Cnt:4",
                                        output, sizeof(output), &size) == CSM_MASSDATA_OK);
    CHECK(size == sizeof(expected_i8) && memcmp(output, expected_i8, size) == 0);
    CHECK(CSM_ConvertArgumentToMassData("<MassData>Sim:Ramp;DT:1D U8;Start:-0.5;Step:128.5;Cnt:4",
                                        output, sizeof(output), &size) == CSM_MASSDATA_OK);
    CHECK(size == sizeof(expected_u8) && memcmp(output, expected_u8, size) == 0);
    CHECK(CSM_ConvertArgumentToMassData(
              "<MassData>Sim:Sine;DT:1D I16;Freq:0;Offset:-0.5;Cnt:1",
              output, sizeof(output), &size) == CSM_MASSDATA_OK);
    CHECK(size == 6u && memcmp(output, "\0\0\0\1\xff\xff", size) == 0);
    CHECK(CSM_ConvertArgumentToMassData(
              "<MassData>Sim:Sine;DT:1D U16;Freq:0;Offset:-0.5;Cnt:1",
              output, sizeof(output), &size) == CSM_MASSDATA_OK);
    CHECK(size == 6u && memcmp(output, "\0\0\0\1\0\0", size) == 0);
    CHECK(CSM_ConvertArgumentToMassData(
              "<MassData>Sim:Ramp;DT:1D U64;Start:18446744073709551615;Step:-1;Cnt:3",
              output, sizeof(output), &size) == CSM_MASSDATA_OK);
    CHECK(size == sizeof(expected_u64) && memcmp(output, expected_u64, size) == 0);
    CHECK(CSM_ConvertArgumentToMassData(
              "<MassData>Sim:Ramp;DT:1D U64;Start:18446744073709551615.0;Step:-1.0;Cnt:3",
              output, sizeof(output), &size) == CSM_MASSDATA_OK);
    CHECK(size == sizeof(expected_u64) && memcmp(output, expected_u64, size) == 0);
    CHECK(CSM_ConvertArgumentToMassData(
              "<MassData>Sim:Ramp;DT:1D U64;Start:184467440737095516150e-1;Step:-1e0;Cnt:3",
              output, sizeof(output), &size) == CSM_MASSDATA_OK);
    CHECK(size == sizeof(expected_u64) && memcmp(output, expected_u64, size) == 0);
    CHECK(CSM_ConvertArgumentToMassData(
              "<MassData>Sim:Ramp;DT:1D I64;Start:-9223372036854775808;Step:1;Cnt:3",
              output, sizeof(output), &size) == CSM_MASSDATA_OK);
    CHECK(size == sizeof(expected_i64) && memcmp(output, expected_i64, size) == 0);
    return 0;
}

static int test_simulated_i32_ramp(void)
{
    const char *argument = "<MassData>Sim:Ramp;DT:1D I32;Cnt:3;Start:1;Inc:2";
    const unsigned char expected[] = {
        0, 0, 0, 3, 0, 0, 0, 1, 0, 0, 0, 3, 0, 0, 0, 5
    };
    unsigned char output[sizeof(expected)];
    size_t size = 0;

    CHECK(CSM_MassDataResolveArgument(argument, &size, NULL) == CSM_MASSDATA_OK);
    CHECK(size == sizeof(expected));
    CHECK(CSM_ConvertArgumentToMassData(argument, output, sizeof(output), &size) ==
          CSM_MASSDATA_OK);
    CHECK(size == sizeof(expected));
    CHECK(memcmp(output, expected, sizeof(expected)) == 0);
          CHECK(CSM_ConvertArgumentToMassData(
              "<MassData>Sim: Ramp  ; DT:1D I32; Cnt:3;Start:1;Inc:2",
              output, sizeof(output), &size) == CSM_MASSDATA_OK);
        CHECK(size == sizeof(expected));
        CHECK(memcmp(output, expected, sizeof(expected)) == 0);
    return 0;
}

static int test_simulation_preserves_existing_reference(void)
{
    const unsigned char original[] = {7, 11, 13, 17};
    unsigned char simulated[16];
    unsigned char output[16];
    char existing_argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    size_t size;

    CHECK(CSM_ConfigMassDataParameterCacheSize(4096, 1) == CSM_MASSDATA_OK);
    CHECK(CSM_ConvertMassDataToArgumentWithDataType(original, sizeof(original), "1D U8",
                                    existing_argument, sizeof(existing_argument)) ==
        CSM_MASSDATA_OK);
    CHECK(CSM_ConvertArgumentToMassData("<MassData>Sim:Ramp;DT:1D I32;Cnt:3;Start:1;Inc:2",
                                        simulated, sizeof(simulated), &size) == CSM_MASSDATA_OK);
    CHECK(size == sizeof(simulated));
    CHECK(CSM_ConvertArgumentToMassData(existing_argument, output, sizeof(output), &size) ==
        CSM_MASSDATA_OK);
    CHECK(size == sizeof(original) && memcmp(output, original, size) == 0);
    return 0;
}

static int test_simulated_values(void)
{
    const unsigned char expected_dbl[] = {
        0, 0, 0, 3, 0x3f, 0xf0, 0, 0, 0, 0, 0, 0,
        0x40, 0x00, 0, 0, 0, 0, 0, 0, 0x40, 0x08, 0, 0, 0, 0, 0, 0
    };
    const unsigned char expected_boolean[] = {0, 0, 0, 6, 1, 1, 0, 0, 1, 1};
    const unsigned char empty_variant[] = {
        0x26, 0, 0x80, 0, 0, 0, 0, 1, 0, 4, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0
    };
    const char *ramp = "<MassData>Sim:Ramp;DT:1D DBL;Cnt:3;St:1;Inc:1";
    const char *sine = "<MassData>Sim:Sine;DT:Waveform;Amp:2;freq:0;Ph:0;Off:3;SR:1000;Cnt:2";
    unsigned char output[128];
    size_t size;
    csm_massdata_operation_t read_before, write_before, read_after, write_after;
    int32_t cache_before, cache_after;

    CHECK(CSM_MassDataParameterStatus(&read_before, &write_before, &cache_before) ==
          CSM_MASSDATA_OK);
    CHECK(CSM_ConvertArgumentToMassData(ramp, output, sizeof(output), &size) == CSM_MASSDATA_OK);
    CHECK(size == sizeof(expected_dbl) && memcmp(output, expected_dbl, size) == 0);
    CHECK(CSM_ConvertArgumentToMassData("<MassData>Sim:Pulse;DT:1D Boolean;Cnt:6;Per:4;Hi:2",
                                output, sizeof(output), &size) == CSM_MASSDATA_OK);
    CHECK(size == sizeof(expected_boolean) && memcmp(output, expected_boolean, size) == 0);
    CHECK(CSM_ConvertArgumentToMassData("<MassData>Sim:Pulse;DT:1D I32;Cnt:3;Per:2;Hi:1",
                                        output, sizeof(output), &size) == CSM_MASSDATA_OK);
    CHECK(size == 16u && memcmp(output, "\0\0\0\3\0\0\0\1\0\0\0\0\0\0\0\1", 16u) == 0);
    CHECK(CSM_ConvertArgumentToMassData("<MassData>Sim:Pulse;DT:1D DBL;Cnt:3;Per:2;Hi:1",
                                        output, sizeof(output), &size) == CSM_MASSDATA_OK);
    CHECK(size == 28u && memcmp(output, "\0\0\0\3\x3f\xf0\0\0\0\0\0\0"
                                        "\0\0\0\0\0\0\0\0\x3f\xf0\0\0\0\0\0\0", 28u) == 0);
    CHECK(CSM_ConvertArgumentToMassData("<MassData>Sim:Pulse;DT:1D SGL;Cnt:3;Per:2;Hi:1",
                                        output, sizeof(output), &size) == CSM_MASSDATA_OK);
    CHECK(size == 16u && memcmp(output, "\0\0\0\3\x3f\x80\0\0\0\0\0\0\x3f\x80\0\0", 16u) == 0);
    CHECK(CSM_ConvertArgumentToMassData("<MassData>Sim:Pulse;DT:1D U8;Cnt:3;Per:2;Hi:0",
                                        output, sizeof(output), &size) == CSM_MASSDATA_OK);
    CHECK(size == 7u && memcmp(output, "\0\0\0\3\0\0\0", 7u) == 0);
    CHECK(CSM_ConvertArgumentToMassData("<MassData>Sim:Pulse;DT:1D U8;Cnt:3;Per:2;Hi:2",
                                        output, sizeof(output), &size) == CSM_MASSDATA_OK);
    CHECK(size == 7u && memcmp(output, "\0\0\0\3\1\1\1", 7u) == 0);
    CHECK(CSM_ConvertArgumentToMassData("<MassData>Sim:Pulse;DT:Waveform;Cnt:2;Per:2;Hi:1;SR:1000",
                                        output, sizeof(output), &size) == CSM_MASSDATA_OK);
    CHECK(size == 73u && memcmp(output + 24u, "\0\0\0\2\x3f\xf0\0\0\0\0\0\0"
                                               "\0\0\0\0\0\0\0\0", 20u) == 0);
    CHECK(CSM_ConvertArgumentToMassData("<MassData>Sim:Triangle;DT:1D I32;Cnt:4;Freq:1;SR:4",
                                        output, sizeof(output), &size) == CSM_MASSDATA_OK);
    CHECK(size == 20u && memcmp(output, "\0\0\0\4\xff\xff\xff\xff\0\0\0\0"
                                        "\0\0\0\1\0\0\0\0", 20u) == 0);
    CHECK(CSM_ConvertArgumentToMassData("<MassData>Sim:Square;DT:1D I32;Cnt:4;Freq:1;SR:4",
                                        output, sizeof(output), &size) == CSM_MASSDATA_OK);
    CHECK(size == 20u && memcmp(output, "\0\0\0\4\0\0\0\1\0\0\0\1"
                                        "\xff\xff\xff\xff\xff\xff\xff\xff", 20u) == 0);
    CHECK(CSM_ConvertArgumentToMassData("<MassData>Sim:Square;DT:1D I32;Cnt:4;Freq:-1;SR:4",
                                        output, sizeof(output), &size) == CSM_MASSDATA_OK);
    CHECK(size == 20u && memcmp(output, "\0\0\0\4\0\0\0\1\xff\xff\xff\xff"
                                        "\xff\xff\xff\xff\0\0\0\1", 20u) == 0);
    CHECK(CSM_ConvertArgumentToMassData("<MassData>Sim:Sawtooth;DT:1D I32;Cnt:4;Freq:1;SR:4",
                                        output, sizeof(output), &size) == CSM_MASSDATA_OK);
    CHECK(size == 20u && memcmp(output, "\0\0\0\4\xff\xff\xff\xff\xff\xff\xff\xff"
                                        "\0\0\0\0\0\0\0\1", 20u) == 0);
    {
        unsigned char previous[128];
        size_t sample;
        CHECK(CSM_ConvertArgumentToMassData("<MassData>Sim:Noise;DT:1D DBL;Cnt:4;Seed:7;Amp:2;Off:3",
                                            output, sizeof(output), &size) == CSM_MASSDATA_OK);
        CHECK(size == 36u);
        CHECK(memcmp(output + 4u, "\x3f\xff\x48\x2f\x6e\x80\0\0", 8u) == 0);
        for (sample = 0; sample < 4u; ++sample) {
            uint64_t bits = 0u;
            double value;
            size_t byte;
            for (byte = 0; byte < 8u; ++byte) bits = (bits << 8) | output[4u + sample * 8u + byte];
            memcpy(&value, &bits, sizeof(value));
            CHECK(value >= 1.0 && value < 5.0);
        }
        memcpy(previous, output, size);
        CHECK(CSM_ConvertArgumentToMassData("<MassData>Sim:Noise;DT:1D DBL;Cnt:4;Seed:7;Amp:2;Off:3",
                                            output, sizeof(output), &size) == CSM_MASSDATA_OK);
        CHECK(size == 36u && memcmp(previous, output, size) == 0);
        CHECK(CSM_ConvertArgumentToMassData("<MassData>Sim:Noise;DT:1D DBL;Cnt:4;Seed:8;Amp:2;Off:3",
                                            output, sizeof(output), &size) == CSM_MASSDATA_OK);
        CHECK(size == 36u && memcmp(previous, output, size) != 0);
    }
        CHECK(CSM_ConvertArgumentToMassData(sine, output, sizeof(output), &size) == CSM_MASSDATA_OK);
    CHECK(size == 73u);
    CHECK(memcmp(output, "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0", 16u) == 0);
    CHECK(memcmp(output + 16u, "\x3f\x50\x62\x4d\xd2\xf1\xa9\xfc", 8u) == 0);
    CHECK(memcmp(output + 24u, "\0\0\0\2\x40\x08\0\0\0\0\0\0"
                              "\x40\x08\0\0\0\0\0\0", 20u) == 0);
    CHECK(memcmp(output + 44u, "\0\0\0\0\0\0\0\0\0", 9u) == 0);
    CHECK(memcmp(output + 53u, empty_variant, sizeof(empty_variant)) == 0);
        CHECK(CSM_MassDataResolveArgument("<MassData>Sim:Sine;DT:Waveform", &size, NULL) == CSM_MASSDATA_OK);
    CHECK(size == 8057u);
    CHECK(CSM_ConvertArgumentToMassData(ramp, output, 1u, &size) ==
          CSM_MASSDATA_ERR_BUFFER_TOO_SMALL && size == sizeof(expected_dbl));
    CHECK(CSM_ConvertArgumentToMassData(ramp, NULL, 1u, &size) == CSM_MASSDATA_ERR_INVALID_ARG);
    CHECK(CSM_MassDataParameterStatus(&read_after, &write_after, &cache_after) == CSM_MASSDATA_OK);
    CHECK(memcmp(&read_before, &read_after, sizeof(read_before)) == 0);
    CHECK(memcmp(&write_before, &write_after, sizeof(write_before)) == 0);
    CHECK(cache_before == cache_after);
    return 0;
}

static int test_simulated_errors(void)
{
    static const char *const invalid[] = {
        "<MassData>Sim:Unknown;DT:Waveform", "<MassData>Sim:Sine;DT:Waveform;Bad:1",
        "<MassData>Sim:Sine  ;DT:Waveform;Bad:1",
        "<MassData>Sim:Sine;DT:Waveform;Amp:1;Amplitude:2", "<MassData>Sim:Sine;DT:1D Boolean",
        "<MassData>Sim:Sine;DT:Waveform;SR:0", "<MassData>Sim:Sine;DT:Waveform;Amp:nan",
        "<MassData>Sim:Sine;DT:Waveform;Amp:1e9999", "<MassData>Sim:Sine;DT:Waveform;Cnt:1000001",
        "<MassData>Sim:Sine;DT:Waveform;Cnt:1.5", "<MassData>Sim:Sine;DT:Waveform;Amp:",
        "<MassData>Sim:Pulse;DT:1D Boolean;Period:0", "<MassData>Sim:Pulse;DT:1D Boolean;Per:5;Hi:6",
        "<MassData>Sim:Pulse;DT:Waveform;SR:0", "<MassData>Sim:Pulse;DT:1D DBL;SR:1000",
        "<MassData>Sim:Pulse;DT:1D Boolean;Freq:1", "<MassData>Sim:Sine;DT:Waveform;",
        "<MassData>Sim:Triangle;DT:1D Boolean", "<MassData>Sim:Square;DT:1D DBL;SR:0",
        "<MassData>Sim:Sawtooth;DT:1D DBL;Seed:1", "<MassData>Sim:Noise;DT:1D Boolean",
        "<MassData>Sim:Noise;DT:1D DBL;Freq:1", "<MassData>Sim:Noise;DT:1D DBL;Ph:0",
        "<MassData>Sim:Noise;DT:1D DBL;Seed:-1", "<MassData>Sim:Noise;DT:1D DBL;Seed:4294967296",
        "<MassData>Sim:Noise;DT:1D DBL;Seed:1.5", "<MassData>Sim:Noise;DT:1D DBL;Seed:1;Sd:2",
        "<MassData>Sim:Noise;DT:Waveform;SR:0", "<MassData>Sim:Noise;DT:1D DBL;SR:1000"
    };
    size_t index;
    size_t size;
    for (index = 0; index < sizeof(invalid) / sizeof(invalid[0]); ++index) {
        CHECK(CSM_MassDataResolveArgument(invalid[index], &size, NULL) == CSM_MASSDATA_ERR_PARSE);
    }
    return 0;
}

static THREAD_RETURN concurrent_simulated_reader(THREAD_ARG opaque)
{
    concurrent_test_t *test = (concurrent_test_t *)opaque;
    const char *argument = "<MassData>Sim:Ramp;DT:1D I32;Cnt:3;Start:1;Inc:2";
    const unsigned char expected[] = {0, 0, 0, 3, 0, 0, 0, 1, 0, 0, 0, 3, 0, 0, 0, 5};
    unsigned char output[sizeof(expected)];
    size_t size;
    int iteration;
    for (iteration = 0; iteration < 500; ++iteration) {
        if (CSM_ConvertArgumentToMassData(argument, output, sizeof(output), &size) !=
                CSM_MASSDATA_OK || size != sizeof(expected) ||
            memcmp(output, expected, sizeof(expected)) != 0) {
            mark_thread_failure(test);
            break;
        }
    }
    THREAD_RETURN_VALUE;
}

static int test_simulated_concurrency(void)
{
    concurrent_test_t test;
    core_thread_t writer;
    core_thread_t readers[4];
    size_t index;
    memset(&test, 0, sizeof(test));
    CHECK(CSM_ConfigMassDataParameterCacheSize(1024 * 1024, 0) == CSM_MASSDATA_OK);
    CHECK(start_core_thread(&writer, concurrent_writer, &test));
    for (index = 0; index < sizeof(readers) / sizeof(readers[0]); ++index)
        CHECK(start_core_thread(&readers[index], concurrent_simulated_reader, &test));
    join_core_thread(writer);
    for (index = 0; index < sizeof(readers) / sizeof(readers[0]); ++index)
        join_core_thread(readers[index]);
    CHECK(!thread_failed(&test));
    return 0;
}

int main(void)
{
    char name[64];
    char invalid_arena[140];
    int32_t initial_capacity[2] = {0, 0x12345678};
    memset(invalid_arena, 'x', sizeof(invalid_arena) - 1u);
    invalid_arena[sizeof(invalid_arena) - 1u] = '\0';
    CHECK(set_env("CSM_MASSDATA_ARENA", invalid_arena) == 0);
    CHECK(test_simulated_reference_dispatch() == 0);
    snprintf(name, sizeof(name), "csm-core-test-%ld", (long)getpid());
    if (set_env("CSM_MASSDATA_ARENA", name) != 0) {
        fprintf(stderr, "cannot set arena environment\n");
        return 2;
    }
    CHECK(sizeof(csm_massdata_operation_t) == 3u * sizeof(int32_t));
    if (test_concurrent_first_attach() != 0) {
        return 1;
    }
    CHECK(CSM_MassDataParameterStatus(NULL, NULL, &initial_capacity[0]) == CSM_MASSDATA_OK);
    CHECK(initial_capacity[0] == 50000000);
    CHECK(initial_capacity[1] == 0x12345678);
    {
        const unsigned char payload[] = {1u, 2u};
        char normal_argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
        unsigned char is_simulated = 1u;
        size_t size = 0u;
        CHECK(CSM_ConvertMassDataToArgument(payload, sizeof(payload), normal_argument,
                                            sizeof(normal_argument)) == CSM_MASSDATA_OK);
        CHECK(CSM_MassDataResolveArgument(normal_argument, &size, &is_simulated) == CSM_MASSDATA_OK);
        CHECK(size == sizeof(payload) && is_simulated == 0u);
    }
    if (test_roundtrip_and_status() != 0) {
        return 1;
    }
    if (test_wrap_and_overwrite() != 0) {
        return 1;
    }
    if (test_config_resets() != 0) {
        return 1;
    }
    if (test_same_capacity_preserves_data() != 0) {
            return 1;
      }
      if (test_config_reset_same_capacity() != 0) {
            return 1;
      }
      if (test_concurrent_reads_and_writes() != 0) {
            return 1;
      }
    if (test_local_writer_progress_under_readers() != 0) {
        return 1;
    }
    if (test_errors_and_empty() != 0 || test_simulated_explicit_data_type() != 0 ||
        test_simulated_numeric_types() != 0 ||
        test_simulated_i32_ramp() != 0 ||
        test_simulation_preserves_existing_reference() != 0 ||
        test_simulated_values() != 0 || test_simulated_errors() != 0 ||
        test_simulated_concurrency() != 0) {
        return 1;
    }
    printf("core behavior tests passed\n");
    return 0;
}
