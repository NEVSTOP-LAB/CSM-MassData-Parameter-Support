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
#include <unistd.h>
#define set_env(name, value) setenv(name, value, 1)
#define THREAD_RETURN void *
#define THREAD_ARG void *
#define THREAD_RETURN_VALUE return NULL
typedef pthread_t core_thread_t;
typedef void *(*core_thread_entry_t)(void *);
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

int main(void)
{
    char name[64];
    int32_t initial_capacity[2] = {0, 0x12345678};
    snprintf(name, sizeof(name), "csm-core-test-%ld", (long)getpid());
    if (set_env("CSM_MASSDATA_ARENA", name) != 0) {
        fprintf(stderr, "cannot set arena environment\n");
        return 2;
    }
    CHECK(sizeof(csm_massdata_operation_t) == 3u * sizeof(int32_t));
    CHECK(CSM_MassDataParameterStatus(NULL, NULL, &initial_capacity[0]) == CSM_MASSDATA_OK);
    CHECK(initial_capacity[0] == 50000000);
    CHECK(initial_capacity[1] == 0x12345678);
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
    if (test_errors_and_empty() != 0) {
        return 1;
    }
    printf("core behavior tests passed\n");
    return 0;
}
