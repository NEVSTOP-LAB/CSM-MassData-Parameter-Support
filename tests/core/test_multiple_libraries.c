#include "posix_feature.h"
#include "csm_massdata.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
typedef HMODULE library_handle_t;
typedef HANDLE test_thread_t;
#define TEST_THREAD_RETURN DWORD WINAPI
#define TEST_THREAD_DONE return 0
#else
#include <dlfcn.h>
#include <pthread.h>
#include <unistd.h>
typedef void *library_handle_t;
typedef pthread_t test_thread_t;
#define TEST_THREAD_RETURN void *
#define TEST_THREAD_DONE return NULL
#endif

typedef csm_massdata_status_t (*write_function_t)(const void *, size_t, char *, size_t);
typedef csm_massdata_status_t (*read_function_t)(const char *, void *, size_t, size_t *);
typedef csm_massdata_status_t (*status_function_t)(csm_massdata_operation_t *,
                                                    csm_massdata_operation_t *, int32_t *);
typedef csm_massdata_status_t (*config_function_t)(int32_t, int32_t);

typedef struct library_api_s {
    library_handle_t handle;
    write_function_t write;
    read_function_t read;
    status_function_t status;
    config_function_t config;
} library_api_t;

typedef struct thread_context_s {
    library_api_t *source;
    library_api_t *target;
    unsigned char value;
    int failed;
} thread_context_t;

static int load_library(const char *path, library_api_t *api)
{
#if defined(_WIN32)
    api->handle = LoadLibraryA(path);
    if (api->handle == NULL) {
        return 0;
    }
#define LOAD_SYMBOL(name) GetProcAddress(api->handle, name)
#else
    api->handle = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (api->handle == NULL) {
        return 0;
    }
#define LOAD_SYMBOL(name) dlsym(api->handle, name)
#endif
    api->write = (write_function_t)LOAD_SYMBOL("CSM_ConvertMassDataToArgument");
    api->read = (read_function_t)LOAD_SYMBOL("CSM_ConvertArgumentToMassData");
    api->status = (status_function_t)LOAD_SYMBOL("CSM_MassDataParameterStatus");
    api->config = (config_function_t)LOAD_SYMBOL("CSM_ConfigMassDataParameterCacheSize");
    if (LOAD_SYMBOL("CSM_SimulateMassData") != NULL) {
        fprintf(stderr, "internal simulation function is exported\n");
        return 0;
    }
#undef LOAD_SYMBOL
    return api->write != NULL && api->read != NULL && api->status != NULL && api->config != NULL;
}

static TEST_THREAD_RETURN exercise_copy(void *opaque)
{
    thread_context_t *context = (thread_context_t *)opaque;
    unsigned char payload[64];
    unsigned char result[64];
    char argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    size_t size;
    int iteration;
    memset(payload, context->value, sizeof(payload));
    for (iteration = 0; iteration < 100; iteration++) {
        size = 0u;
        if (context->source->write(payload, sizeof(payload), argument, sizeof(argument)) != 0 ||
            context->target->read(argument, result, sizeof(result), &size) != 0 ||
            size != sizeof(payload) || memcmp(payload, result, sizeof(payload)) != 0) {
            context->failed = 1;
            break;
        }
    }
    TEST_THREAD_DONE;
}

int main(int argc, char **argv)
{
    library_api_t libraries[2] = {{0}, {0}};
    thread_context_t contexts[4];
    test_thread_t threads[4];
    csm_massdata_operation_t first;
    csm_massdata_operation_t second;
    unsigned char payload[32] = {1};
    unsigned char result[32];
    char arena[64];
    char argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    size_t size = 0u;
    int index;
    if (argc != 3) {
        return 2;
    }
#if defined(_WIN32)
    snprintf(arena, sizeof(arena), "native-copies-%lu", (unsigned long)GetCurrentProcessId());
    if (!SetEnvironmentVariableA("CSM_MASSDATA_ARENA", arena)) {
        return 2;
    }
#else
    snprintf(arena, sizeof(arena), "native-copies-%lu", (unsigned long)getpid());
    if (setenv("CSM_MASSDATA_ARENA", arena, 1) != 0) {
        return 2;
    }
#endif
    if (!load_library(argv[1], &libraries[0]) || !load_library(argv[2], &libraries[1])) {
        fprintf(stderr, "cannot load both library copies\n");
        return 1;
    }
    if (libraries[0].handle == libraries[1].handle) {
        fprintf(stderr, "library paths resolved to the same module\n");
        return 1;
    }
    for (index = 0; index < 4; index++) {
        contexts[index].source = &libraries[index % 2];
        contexts[index].target = &libraries[1 - index % 2];
        contexts[index].value = (unsigned char)(index + 1);
        contexts[index].failed = 0;
#if defined(_WIN32)
        threads[index] = CreateThread(NULL, 0, exercise_copy, &contexts[index], 0, NULL);
        if (threads[index] == NULL) {
            return 1;
        }
#else
        if (pthread_create(&threads[index], NULL, exercise_copy, &contexts[index]) != 0) {
            return 1;
        }
#endif
    }
    for (index = 0; index < 4; index++) {
#if defined(_WIN32)
        WaitForSingleObject(threads[index], INFINITE);
        CloseHandle(threads[index]);
#else
        pthread_join(threads[index], NULL);
#endif
        if (contexts[index].failed) {
            fprintf(stderr, "parallel cross-copy read/write failed\n");
            return 1;
        }
    }
    if (libraries[0].write(payload, sizeof(payload), argument, sizeof(argument)) != 0 ||
        libraries[1].read(argument, result, sizeof(result), &size) != 0 ||
        size != sizeof(payload) || memcmp(payload, result, size) != 0 ||
        libraries[0].status(&first, NULL, NULL) != 0 ||
        libraries[1].status(&second, NULL, NULL) != 0 ||
        first.start != second.start || first.size != (int32_t)size ||
        first.size != second.size || first.total != second.total) {
        fprintf(stderr, "cross-copy data or status mismatch\n");
        return 1;
    }
    if (libraries[1].config(4096, 1) != 0 ||
        libraries[0].status(&first, NULL, NULL) != 0 ||
        libraries[1].status(&second, NULL, NULL) != 0 ||
        first.start != 0 || first.size != 0 || first.total != 4096 ||
        second.start != first.start || second.size != first.size || second.total != first.total) {
        fprintf(stderr, "cross-copy reset mismatch\n");
        return 1;
    }
    puts("multiple library copies passed");
    return 0;
}