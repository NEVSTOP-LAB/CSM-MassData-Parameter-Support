#define _CRT_SECURE_NO_WARNINGS
#if !defined(_WIN32)
#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#endif

#include "csm_massdata.h"

#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <wchar.h>
#else
#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
static int g_arena_dir_fd = -1;
static int g_arena_base_fd = -1;
#endif

#define CSM_ARENA_MAGIC          0x41534D43u
#define CSM_CONTROL_SIZE         4096u
#define CSM_SLOT_SIZE            512u
#define CSM_ACTIVE_OFFSET        1024u
#define CSM_ARENA_NAME_MAX       128u
#define CSM_FNV_OFFSET           1469598103934665603ull
#define CSM_FNV_PRIME            1099511628211ull
#define CSM_MAX_CAPACITY         ((uint64_t)(1024u * 1024u * 1024u))

#define CSM_PREFIX               "<MassData>"

#include "csm_simulation.h"

static csm_massdata_status_t csm_internal_simulate_massdata(const csm_sim_config_t *parameters,
                                                             void *data,
                                                             size_t data_cap,
                                                             size_t *data_size_out);

typedef enum csm_acquire_result_e {
    ACQ_OK = 0,
    ACQ_BUSY = 1,
    ACQ_IO = -1
} csm_acquire_result_t;

#ifdef _WIN32
typedef struct os_file_s {
    HANDLE handle;
} os_file_t;
#define OS_FILE_INVALID(f) ((f).handle == INVALID_HANDLE_VALUE)
#else
typedef struct os_file_s {
    int fd;
} os_file_t;
#define OS_FILE_INVALID(f) ((f).fd < 0)
#endif

#pragma pack(push, 1)
typedef struct csm_header_s {
    uint32_t magic;
    uint32_t version;
    uint32_t state;
    uint32_t seq;
    uint64_t data_gen;
    uint64_t capacity;
    uint64_t write_total;
    uint64_t floor;
    uint64_t pending_start;
    uint64_t pending_size;
    uint64_t last_read_start;
    uint64_t last_read_size;
    uint64_t last_write_start;
    uint64_t last_write_size;
    uint64_t instance_id;
    char name[CSM_ARENA_NAME_MAX];
    uint32_t crc;
} csm_header_t;
#pragma pack(pop)

_Static_assert(sizeof(csm_header_t) <= CSM_SLOT_SIZE, "header does not fit a control slot");

typedef struct arena_paths_s {
    char base[1500];
    char dir[1900];
    char control[2048];
    char access[2048];
    char gate[2048];
    char init[2048];
    char life[2048];
} arena_paths_t;

typedef struct csm_context_s {
    uint32_t attached;
    int keep_name;
    char name[CSM_ARENA_NAME_MAX];
    arena_paths_t paths;
    os_file_t life;
    size_t default_capacity;
    os_file_t status_life;
    os_file_t status_file;
    void *status_view;
    char status_path[2048];
    char status_life_path[2048];
} csm_context_t;

typedef struct csm_process_status_s {
    uint32_t lock;
    uint32_t reserved;
    uint64_t last_read_start;
    uint64_t last_read_size;
} csm_process_status_t;

static csm_context_t g_ctx;

static void csm_internal_os_cleanup_stale_arenas(const char *base, const char *current_leaf);
static int csm_internal_os_remove_arena_directory(const char *path);
static void csm_internal_os_sleep_ms(unsigned ms);
static void csm_internal_os_yield(void);
static uint32_t csm_internal_atomic_load_u32(const void *addr);
static uint32_t csm_internal_atomic_exchange_u32(void *addr, uint32_t value);
static void csm_internal_atomic_increment_u32(void *addr);
static void csm_internal_atomic_decrement_u32(void *addr);

typedef struct ctrl_cache_s {
    void *view;
    int valid;
    int refs;
} ctrl_cache_t;

typedef struct data_cache_s {
    void *view;
    uint64_t generation;
    uint64_t length;
    int valid;
    int refs;
} data_cache_t;

static ctrl_cache_t g_ctrl_cache;
static data_cache_t g_data_cache;
static void csm_internal_evict_data_cache(void);
static int csm_internal_data_cache_is_current(const csm_header_t *h);

#if defined(_WIN32)
static SRWLOCK g_attach_guard = SRWLOCK_INIT;
static SRWLOCK g_local_lock = SRWLOCK_INIT;
static SRWLOCK g_local_state_guard = SRWLOCK_INIT;
static CONDITION_VARIABLE g_local_state_cond = CONDITION_VARIABLE_INIT;
static SRWLOCK g_cache_guard = SRWLOCK_INIT;
static SRWLOCK g_access_guard = SRWLOCK_INIT;
static CONDITION_VARIABLE g_access_cond = CONDITION_VARIABLE_INIT;
static os_file_t g_access_file = {INVALID_HANDLE_VALUE};
static os_file_t g_gate_file = {INVALID_HANDLE_VALUE};
#else
static pthread_mutex_t g_attach_guard = PTHREAD_MUTEX_INITIALIZER;
static pthread_rwlock_t g_local_lock;
static pthread_mutex_t g_local_state_guard = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_local_state_cond = PTHREAD_COND_INITIALIZER;
static pthread_mutex_t g_cache_guard = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_access_guard = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_access_cond = PTHREAD_COND_INITIALIZER;
static os_file_t g_access_file = {-1};
static os_file_t g_gate_file = {-1};
static int g_local_lock_initialized;
#endif
static uint32_t g_access_readers;
static int g_access_file_open;
static int g_access_draining;
static int g_access_reader_starting;
static uint32_t g_detaching;
static uint32_t g_local_writer_pending;

static void csm_internal_cache_guard_lock(void)
{
#if defined(_WIN32)
    AcquireSRWLockExclusive(&g_cache_guard);
#else
    pthread_mutex_lock(&g_cache_guard);
#endif
}

static void csm_internal_cache_guard_unlock(void)
{
#if defined(_WIN32)
    ReleaseSRWLockExclusive(&g_cache_guard);
#else
    pthread_mutex_unlock(&g_cache_guard);
#endif
}

static void csm_internal_local_state_lock(void)
{
#if defined(_WIN32)
    AcquireSRWLockExclusive(&g_local_state_guard);
#else
    pthread_mutex_lock(&g_local_state_guard);
#endif
}

static void csm_internal_local_state_unlock(void)
{
#if defined(_WIN32)
    ReleaseSRWLockExclusive(&g_local_state_guard);
#else
    pthread_mutex_unlock(&g_local_state_guard);
#endif
}

static void csm_internal_local_state_wait(void)
{
#if defined(_WIN32)
    (void)SleepConditionVariableSRW(&g_local_state_cond, &g_local_state_guard, INFINITE, 0);
#else
    (void)pthread_cond_wait(&g_local_state_cond, &g_local_state_guard);
#endif
}

static void csm_internal_local_state_notify_all(void)
{
#if defined(_WIN32)
    WakeAllConditionVariable(&g_local_state_cond);
#else
    (void)pthread_cond_broadcast(&g_local_state_cond);
#endif
}

static void csm_internal_local_read_lock(void)
{
    if (csm_internal_atomic_load_u32(&g_local_writer_pending) != 0u) {
        csm_internal_local_state_lock();
        while (csm_internal_atomic_load_u32(&g_local_writer_pending) != 0u) {
            csm_internal_local_state_wait();
        }
        csm_internal_local_state_unlock();
    }
#if defined(_WIN32)
    AcquireSRWLockShared(&g_local_lock);
#else
    pthread_rwlock_rdlock(&g_local_lock);
#endif
}

static void csm_internal_local_read_unlock(void)
{
#if defined(_WIN32)
    ReleaseSRWLockShared(&g_local_lock);
#else
    pthread_rwlock_unlock(&g_local_lock);
#endif
}

static void csm_internal_local_write_lock(void)
{
    csm_internal_local_state_lock();
    csm_internal_atomic_increment_u32(&g_local_writer_pending);
    csm_internal_local_state_unlock();
#if defined(_WIN32)
    AcquireSRWLockExclusive(&g_local_lock);
#else
    pthread_rwlock_wrlock(&g_local_lock);
#endif
    csm_internal_local_state_lock();
    csm_internal_atomic_decrement_u32(&g_local_writer_pending);
    csm_internal_local_state_notify_all();
    csm_internal_local_state_unlock();
}

static void csm_internal_local_write_unlock(void)
{
#if defined(_WIN32)
    ReleaseSRWLockExclusive(&g_local_lock);
#else
    pthread_rwlock_unlock(&g_local_lock);
#endif
}

#if !defined(_WIN32)
static int csm_internal_initialize_local_lock(void)
{
    pthread_rwlockattr_t attr;
    int rc;
#if defined(__GLIBC__)
    if (pthread_rwlockattr_init(&attr) == 0) {
        if (pthread_rwlockattr_setkind_np(
                &attr, PTHREAD_RWLOCK_PREFER_WRITER_NONRECURSIVE_NP) == 0) {
            rc = pthread_rwlock_init(&g_local_lock, &attr);
        } else {
            rc = pthread_rwlock_init(&g_local_lock, NULL);
        }
        pthread_rwlockattr_destroy(&attr);
        return rc == 0;
    }
#endif
    rc = pthread_rwlock_init(&g_local_lock, NULL);
    return rc == 0;
}
#endif

static void csm_internal_attach_guard_lock(void)
{
#if defined(_WIN32)
    AcquireSRWLockExclusive(&g_attach_guard);
#else
    pthread_mutex_lock(&g_attach_guard);
#endif
}

static void csm_internal_attach_guard_unlock(void)
{
#if defined(_WIN32)
    ReleaseSRWLockExclusive(&g_attach_guard);
#else
    pthread_mutex_unlock(&g_attach_guard);
#endif
}

static void csm_internal_access_guard_lock(void)
{
#if defined(_WIN32)
    AcquireSRWLockExclusive(&g_access_guard);
#else
    pthread_mutex_lock(&g_access_guard);
#endif
}

static void csm_internal_access_guard_unlock(void)
{
#if defined(_WIN32)
    ReleaseSRWLockExclusive(&g_access_guard);
#else
    pthread_mutex_unlock(&g_access_guard);
#endif
}

static void csm_internal_access_guard_wait(void)
{
#if defined(_WIN32)
    (void)SleepConditionVariableSRW(&g_access_cond, &g_access_guard, INFINITE, 0);
#else
    (void)pthread_cond_wait(&g_access_cond, &g_access_guard);
#endif
}

static void csm_internal_access_guard_notify_all(void)
{
#if defined(_WIN32)
    WakeAllConditionVariable(&g_access_cond);
#else
    (void)pthread_cond_broadcast(&g_access_cond);
#endif
}

static int csm_internal_record_read_local(uint64_t start, uint64_t size);
static int csm_internal_copy_read_status(csm_massdata_operation_t *operation,
                                         const csm_header_t *header);

static int csm_internal_ascii_equal_ci(const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0') {
        char ca = *a++;
        char cb = *b++;
        if (ca >= 'A' && ca <= 'Z') {
            ca = (char)(ca - 'A' + 'a');
        }
        if (cb >= 'A' && cb <= 'Z') {
            cb = (char)(cb - 'A' + 'a');
        }
        if (ca != cb) {
            return 0;
        }
    }
    return *a == '\0' && *b == '\0';
}

static int csm_internal_process_name_is_labview(const char *name)
{
    const char *base;
    size_t len;
    if (name == NULL) {
        return 0;
    }
    base = name;
    while (*name != '\0') {
        if (*name == '/' || *name == '\\') {
            base = name + 1;
        }
        name++;
    }
    len = strlen(base);
    if (len > 4u && csm_internal_ascii_equal_ci(base + len - 4u, ".exe")) {
        len -= 4u;
    }
    if (len == 7u) {
        char trial[8];
        memcpy(trial, base, 7u);
        trial[7] = '\0';
        return csm_internal_ascii_equal_ci(trial, "labview");
    }
    if (len == 9u) {
        char trial[10];
        memcpy(trial, base, 9u);
        trial[9] = '\0';
        return csm_internal_ascii_equal_ci(trial, "labview64");
    }
    return 0;
}

static int csm_internal_arena_leaf_valid(const char *name)
{
    size_t i;
    if (name == NULL || strlen(name) != 16u) {
        return 0;
    }
    for (i = 0; i < 16u; i++) {
        if (!((name[i] >= '0' && name[i] <= '9') ||
              (name[i] >= 'a' && name[i] <= 'f'))) {
            return 0;
        }
    }
    return 1;
}

static int csm_internal_status_file_name(const char *name)
{
    size_t index;
    if (strncmp(name, "status-", 7u) != 0 || strlen(name) < 19u ||
        (strcmp(name + 15u, ".bin") != 0 && strcmp(name + 15u, ".lock") != 0)) {
        return 0;
    }
    for (index = 7u; index < 15u; index++) {
        if (!((name[index] >= '0' && name[index] <= '9') ||
              (name[index] >= 'a' && name[index] <= 'f'))) {
            return 0;
        }
    }
    return 1;
}

static void csm_internal_memory_barrier(void)
{
#if defined(_WIN32)
    MemoryBarrier();
#else
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}

static uint32_t csm_internal_atomic_load_u32(const void *addr)
{
#if defined(_WIN32)
    return (uint32_t)InterlockedCompareExchange((volatile LONG *)addr, 0, 0);
#else
    return __atomic_load_n((const uint32_t *)addr, __ATOMIC_ACQUIRE);
#endif
}

static void csm_internal_atomic_store_u32(void *addr, uint32_t value)
{
#if defined(_WIN32)
    InterlockedExchange((volatile LONG *)addr, (LONG)value);
#else
    __atomic_store_n((uint32_t *)addr, value, __ATOMIC_RELEASE);
#endif
}

static uint32_t csm_internal_atomic_exchange_u32(void *addr, uint32_t value)
{
#if defined(_WIN32)
    return (uint32_t)InterlockedExchange((volatile LONG *)addr, (LONG)value);
#else
    return __atomic_exchange_n((uint32_t *)addr, value, __ATOMIC_ACQ_REL);
#endif
}

static void csm_internal_atomic_increment_u32(void *addr)
{
#if defined(_WIN32)
    InterlockedIncrement((volatile LONG *)addr);
#else
    __atomic_add_fetch((uint32_t *)addr, 1u, __ATOMIC_ACQ_REL);
#endif
}

static void csm_internal_atomic_decrement_u32(void *addr)
{
#if defined(_WIN32)
    InterlockedDecrement((volatile LONG *)addr);
#else
    __atomic_sub_fetch((uint32_t *)addr, 1u, __ATOMIC_ACQ_REL);
#endif
}

/* ------------------------------------------------------------------------- */
/*  Platform file, mapping and locking                                      */
/* ------------------------------------------------------------------------- */

#if defined(_WIN32)
static int csm_internal_utf8_to_wide(const char *s, wchar_t *out, int cap)
{
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, out, cap);
    return n > 0;
}

static int csm_internal_wide_to_utf8(const wchar_t *s, char *out, int cap)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, s, -1, out, cap, NULL, NULL);
    return n > 0;
}

/* Returns 1 when set and non-empty, 0 when unset or empty, -1 when set but unusable. */
static int csm_internal_os_getenv(const char *name, char *out, size_t cap)
{
    wchar_t wname[128];
    wchar_t wvalue[1024];
    DWORD n;
    if (!csm_internal_utf8_to_wide(name, wname, (int)(sizeof(wname) / sizeof(wname[0])))) {
        return -1;
    }
    n = GetEnvironmentVariableW(wname, wvalue, (DWORD)(sizeof(wvalue) / sizeof(wvalue[0])));
    if (n == 0) {
        return 0;
    }
    if (n >= sizeof(wvalue) / sizeof(wvalue[0]) || !csm_internal_wide_to_utf8(wvalue, out, (int)cap)) {
        return -1;
    }
    return 1;
}

static int csm_internal_os_ensure_dir_tree(const char *path)
{
    wchar_t wpath[1024];
    size_t i;
    size_t len;
    size_t start;
    if (!csm_internal_utf8_to_wide(path, wpath, (int)(sizeof(wpath) / sizeof(wpath[0])))) {
        return 0;
    }
    len = wcslen(wpath);
    for (i = 0; i < len; i++) {
        if (wpath[i] == L'/') {
            wpath[i] = L'\\';
        }
    }
    if (len >= 2u && wpath[0] == L'\\' && wpath[1] == L'\\') {
        size_t server_end = 2u;
        size_t share_end;
        while (server_end < len && wpath[server_end] != L'\\' && wpath[server_end] != L'/') {
            server_end++;
        }
        if (server_end == len) {
            return 0;
        }
        share_end = server_end + 1u;
        while (share_end < len && wpath[share_end] != L'\\' && wpath[share_end] != L'/') {
            share_end++;
        }
        if (share_end == server_end + 1u) {
            return 0;
        }
        {
            wchar_t saved = wpath[share_end];
            wpath[share_end] = L'\0';
            DWORD attributes = GetFileAttributesW(wpath);
            wpath[share_end] = saved;
            if (attributes == INVALID_FILE_ATTRIBUTES ||
                (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0u) {
                return 0;
            }
        }
        start = share_end + 1u;
    } else {
        if (len < 3u || wpath[1] != L':' ||
            (wpath[2] != L'\\' && wpath[2] != L'/')) {
            return 0;
        }
        start = 3u;
    }
    for (i = start; i <= len; i++) {
        if (wpath[i] == L'/' || wpath[i] == L'\\' || wpath[i] == L'\0') {
            wchar_t saved = wpath[i];
            wpath[i] = L'\0';
            if (wpath[0] != L'\0') {
                if (!CreateDirectoryW(wpath, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) {
                    return 0;
                }
            }
            wpath[i] = saved;
        }
    }
    return 1;
}

static int csm_internal_os_open_file(const char *path, int create, os_file_t *out)
{
    wchar_t wpath[1024];
    DWORD disposition = create ? OPEN_ALWAYS : OPEN_EXISTING;
    if (!csm_internal_utf8_to_wide(path, wpath, (int)(sizeof(wpath) / sizeof(wpath[0])))) {
        return 0;
    }
    out->handle = CreateFileW(wpath, GENERIC_READ | GENERIC_WRITE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, disposition, FILE_ATTRIBUTE_TEMPORARY, NULL);
    return out->handle != INVALID_HANDLE_VALUE;
}

static void csm_internal_os_close_file(os_file_t *f)
{
    if (!OS_FILE_INVALID(*f)) {
        CloseHandle(f->handle);
        f->handle = INVALID_HANDLE_VALUE;
    }
}

static int csm_internal_os_file_size(os_file_t f, uint64_t *size)
{
    LARGE_INTEGER n;
    if (!GetFileSizeEx(f.handle, &n) || n.QuadPart < 0) {
        return 0;
    }
    *size = (uint64_t)n.QuadPart;
    return 1;
}

static int csm_internal_os_set_file_size(os_file_t f, uint64_t size)
{
    LARGE_INTEGER n;
    n.QuadPart = (LONGLONG)size;
    if (size > (uint64_t)INT64_MAX) {
        return 0;
    }
    if (!SetFilePointerEx(f.handle, n, NULL, FILE_BEGIN)) {
        return 0;
    }
    return SetEndOfFile(f.handle) != 0;
}

static int csm_internal_os_map_file(os_file_t f, uint64_t length, void **addr)
{
    HANDLE mapping;
    void *view;
    if (length == 0 || length > (uint64_t)SIZE_MAX) {
        return 0;
    }
    mapping = CreateFileMappingW(f.handle, NULL, PAGE_READWRITE, 0, 0, NULL);
    if (mapping == NULL) {
        return 0;
    }
    view = MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, (SIZE_T)length);
    CloseHandle(mapping);
    if (view == NULL) {
        return 0;
    }
    *addr = view;
    return 1;
}

static void csm_internal_os_unmap_file(void *addr, uint64_t length)
{
    (void)length;
    if (addr != NULL) {
        UnmapViewOfFile(addr);
    }
}

static csm_acquire_result_t csm_internal_os_lock_file(os_file_t f, int exclusive, int nonblock)
{
    OVERLAPPED ov;
    DWORD flags = (exclusive ? LOCKFILE_EXCLUSIVE_LOCK : 0) |
                  (nonblock ? LOCKFILE_FAIL_IMMEDIATELY : 0);
    memset(&ov, 0, sizeof(ov));
    if (LockFileEx(f.handle, flags, 0, 1, 0, &ov)) {
        return ACQ_OK;
    }
    if (nonblock && GetLastError() == ERROR_LOCK_VIOLATION) {
        return ACQ_BUSY;
    }
    return ACQ_IO;
}

static int csm_internal_os_unlock_file(os_file_t f)
{
    OVERLAPPED ov;
    memset(&ov, 0, sizeof(ov));
    return UnlockFileEx(f.handle, 0, 1, 0, &ov) != 0;
}

/* True when the locked handle still refers to the file currently linked at path. */
static int csm_internal_os_lock_is_current(os_file_t f, const char *path)
{
    BY_HANDLE_FILE_INFORMATION held;
    BY_HANDLE_FILE_INFORMATION named;
    os_file_t probe;
    int same;
    if (!GetFileInformationByHandle(f.handle, &held) || held.nNumberOfLinks == 0u) {
        return 0;
    }
    if (!csm_internal_os_open_file(path, 0, &probe)) {
        return 0;
    }
    same = GetFileInformationByHandle(probe.handle, &named) &&
           held.dwVolumeSerialNumber == named.dwVolumeSerialNumber &&
           held.nFileIndexHigh == named.nFileIndexHigh &&
           held.nFileIndexLow == named.nFileIndexLow;
    csm_internal_os_close_file(&probe);
    return same;
}

static int csm_internal_os_last_error_transient(void)
{
    DWORD error = GetLastError();
    return error == ERROR_ACCESS_DENIED || error == ERROR_DELETE_PENDING ||
           error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

static void csm_internal_os_sleep_ms(unsigned ms)
{
    Sleep((DWORD)ms);
}

static void csm_internal_os_yield(void)
{
    SwitchToThread();
}

static int csm_internal_os_delete_file(const char *path)
{
    wchar_t wpath[1024];
    if (!csm_internal_utf8_to_wide(path, wpath, (int)(sizeof(wpath) / sizeof(wpath[0])))) {
        return 0;
    }
    return DeleteFileW(wpath) != 0;
}

static int csm_internal_os_remove_data_files(const char *dir)
{
    wchar_t wpattern[1024];
    WIN32_FIND_DATAW data;
    HANDLE h;
    char pattern[1900];
    char path[2048];
    if (snprintf(pattern, sizeof(pattern), "%s/data-*.bin", dir) >= (int)sizeof(pattern)) {
        return 0;
    }
    if (!csm_internal_utf8_to_wide(pattern, wpattern, (int)(sizeof(wpattern) / sizeof(wpattern[0])))) {
        return 0;
    }
    h = FindFirstFileW(wpattern, &data);
    if (h == INVALID_HANDLE_VALUE) {
        return GetLastError() == ERROR_FILE_NOT_FOUND;
    }
    do {
        char name[1024];
        if (!csm_internal_wide_to_utf8(data.cFileName, name, (int)sizeof(name))) {
            continue;
        }
        if (snprintf(path, sizeof(path), "%s/%s", dir, name) < (int)sizeof(path)) {
            csm_internal_os_delete_file(path);
        }
    } while (FindNextFileW(h, &data));
    FindClose(h);
    return 1;
}

static void csm_internal_os_remove_status_files(const char *dir)
{
    wchar_t wpattern[1024];
    WIN32_FIND_DATAW data;
    HANDLE search;
    char pattern[1900];
    char path[2048];
    if (snprintf(pattern, sizeof(pattern), "%s/status-*", dir) >= (int)sizeof(pattern) ||
        !csm_internal_utf8_to_wide(pattern, wpattern, (int)(sizeof(wpattern) / sizeof(wpattern[0])))) {
        return;
    }
    search = FindFirstFileW(wpattern, &data);
    if (search == INVALID_HANDLE_VALUE) {
        return;
    }
    do {
        char name[1024];
        if (csm_internal_wide_to_utf8(data.cFileName, name, (int)sizeof(name)) &&
            csm_internal_status_file_name(name) &&
            snprintf(path, sizeof(path), "%s/%s", dir, name) < (int)sizeof(path)) {
            csm_internal_os_delete_file(path);
        }
    } while (FindNextFileW(search, &data));
    FindClose(search);
}

static int csm_internal_os_remove_arena_directory(const char *path)
{
    wchar_t wpath[1024];
    return csm_internal_utf8_to_wide(path, wpath, (int)(sizeof(wpath) / sizeof(wpath[0]))) &&
           RemoveDirectoryW(wpath) != 0;
}

static void csm_internal_os_cleanup_stale_arenas(const char *base, const char *current_leaf)
{
    wchar_t wpattern[1024];
    WIN32_FIND_DATAW entry;
    HANDLE search;
    char pattern[1900];
    if (snprintf(pattern, sizeof(pattern), "%s/*", base) >= (int)sizeof(pattern) ||
        !csm_internal_utf8_to_wide(pattern, wpattern, (int)(sizeof(wpattern) / sizeof(wpattern[0])))) {
        return;
    }
    search = FindFirstFileW(wpattern, &entry);
    if (search == INVALID_HANDLE_VALUE) {
        return;
    }
    do {
        char leaf[128];
        char directory[1900];
        char init_path[2048];
        char life_path[2048];
        char control_path[2048];
        char access_path[2048];
        char gate_path[2048];
        os_file_t init = {INVALID_HANDLE_VALUE};
        os_file_t life = {INVALID_HANDLE_VALUE};
        int init_locked = 0;
        int life_locked = 0;
        if ((entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0u ||
            !csm_internal_wide_to_utf8(entry.cFileName, leaf, (int)sizeof(leaf)) ||
            !csm_internal_arena_leaf_valid(leaf) || strcmp(leaf, current_leaf) == 0 ||
            snprintf(directory, sizeof(directory), "%s/%s", base, leaf) >=
                (int)sizeof(directory) ||
            snprintf(init_path, sizeof(init_path), "%s/init.lock", directory) >=
                (int)sizeof(init_path) ||
            snprintf(life_path, sizeof(life_path), "%s/life.lock", directory) >=
                (int)sizeof(life_path) ||
            snprintf(control_path, sizeof(control_path), "%s/control.bin", directory) >=
                (int)sizeof(control_path) ||
            snprintf(access_path, sizeof(access_path), "%s/access.lock", directory) >=
                (int)sizeof(access_path) ||
            snprintf(gate_path, sizeof(gate_path), "%s/gate.lock", directory) >=
                (int)sizeof(gate_path)) {
            continue;
        }
        if (!csm_internal_os_open_file(init_path, 1, &init) ||
            csm_internal_os_lock_file(init, 1, 1) != ACQ_OK) {
            csm_internal_os_close_file(&init);
            continue;
        }
        init_locked = 1;
        if (!csm_internal_os_lock_is_current(init, init_path) ||
            !csm_internal_os_open_file(life_path, 1, &life) ||
            csm_internal_os_lock_file(life, 1, 1) != ACQ_OK) {
            csm_internal_os_close_file(&life);
            csm_internal_os_unlock_file(init);
            csm_internal_os_close_file(&init);
            continue;
        }
        life_locked = 1;
        if (csm_internal_os_remove_data_files(directory)) {
            csm_internal_os_remove_status_files(directory);
            csm_internal_os_delete_file(control_path);
            csm_internal_os_delete_file(access_path);
            csm_internal_os_delete_file(gate_path);
            csm_internal_os_delete_file(life_path);
            csm_internal_os_delete_file(init_path);
            csm_internal_os_unlock_file(life);
            csm_internal_os_close_file(&life);
            life_locked = 0;
            csm_internal_os_unlock_file(init);
            csm_internal_os_close_file(&init);
            init_locked = 0;
            csm_internal_os_remove_arena_directory(directory);
        }
        if (life_locked) {
            csm_internal_os_unlock_file(life);
            csm_internal_os_close_file(&life);
        }
        if (init_locked) {
            csm_internal_os_unlock_file(init);
            csm_internal_os_close_file(&init);
        }
    } while (FindNextFileW(search, &entry));
    FindClose(search);
}

static void csm_internal_os_pin_library(void)
{
    HMODULE module = NULL;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                       GET_MODULE_HANDLE_EX_FLAG_PIN,
                       (LPCWSTR)&csm_internal_os_pin_library, &module);
}

static uint64_t csm_internal_os_instance_seed(void)
{
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    return (uint64_t)q.QuadPart ^ ((uint64_t)GetCurrentProcessId() << 32) ^
           (uint64_t)(uintptr_t)&g_ctx;
}

static uint32_t csm_internal_os_current_pid(void)
{
    return (uint32_t)GetCurrentProcessId();
}

static uint32_t csm_internal_os_find_labview_pid(void)
{
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    DWORD pid;
    int depth;
    uint32_t found = 0;
    if (snapshot == INVALID_HANDLE_VALUE) {
        return 0;
    }
    pid = GetCurrentProcessId();
    {
        FILETIME created;
        FILETIME exited;
        FILETIME kernel;
        FILETIME user;
        if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) {
            CloseHandle(snapshot);
            return 0;
        }
        for (depth = 0; depth < 32; depth++) {
            PROCESSENTRY32W entry;
            BOOL ok;
            int exists = 0;
            entry.dwSize = (DWORD)sizeof(entry);
            ok = Process32FirstW(snapshot, &entry);
            while (ok) {
                if (entry.th32ProcessID == pid) {
                    exists = 1;
                    {
                        char image[1024];
                        if (WideCharToMultiByte(CP_UTF8, 0, entry.szExeFile, -1,
                                                image, (int)sizeof(image), NULL, NULL) > 0 &&
                            csm_internal_process_name_is_labview(image)) {
                            found = (uint32_t)pid;
                        }
                    }
                    if (found == 0u && entry.th32ParentProcessID != 0u &&
                        entry.th32ParentProcessID != pid) {
                        HANDLE parent = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,
                                                    FALSE, entry.th32ParentProcessID);
                        FILETIME parent_created;
                        if (parent == NULL ||
                            !GetProcessTimes(parent, &parent_created, &exited, &kernel, &user)) {
                            if (parent != NULL) {
                                CloseHandle(parent);
                            }
                            exists = 0;
                            break;
                        }
                        CloseHandle(parent);
                        if (CompareFileTime(&parent_created, &created) >= 0) {
                            exists = 0;
                            break;
                        }
                        created = parent_created;
                    }
                    break;
                }
                ok = Process32NextW(snapshot, &entry);
            }
            if (!exists || found != 0u) {
                break;
            }
            pid = entry.th32ParentProcessID;
        }
    }
    CloseHandle(snapshot);
    return found;
}

#else

/* Returns 1 when set and non-empty, 0 when unset or empty, -1 when set but unusable. */
static int csm_internal_os_getenv(const char *name, char *out, size_t cap)
{
    const char *v = getenv(name);
    size_t n;
    if (v == NULL || v[0] == '\0') {
        return 0;
    }
    n = strlen(v);
    if (n >= cap) {
        return -1;
    }
    memcpy(out, v, n + 1u);
    return 1;
}

static int csm_internal_os_open_arena_directory(const char *path)
{
    char component[256];
    const char *cursor;
    struct stat st;
    int fd;
    if (g_arena_dir_fd >= 0) {
        close(g_arena_dir_fd);
        g_arena_dir_fd = -1;
    }
    if (g_arena_base_fd >= 0) {
        close(g_arena_base_fd);
        g_arena_base_fd = -1;
    }
    if (path[0] != '/') {
        return 0;
    }
    fd = open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) {
        return 0;
    }
    cursor = path + 1;
    while (*cursor != '\0') {
        const char *end;
        size_t length;
        int next;
        while (*cursor == '/') {
            cursor++;
        }
        if (*cursor == '\0') {
            break;
        }
        end = strchr(cursor, '/');
        length = end == NULL ? strlen(cursor) : (size_t)(end - cursor);
        if (length == 0u || length >= sizeof(component)) {
            close(fd);
            errno = ENAMETOOLONG;
            return 0;
        }
        memcpy(component, cursor, length);
        component[length] = '\0';
        if (end == NULL) {
            if (fstat(fd, &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != getuid() ||
                (st.st_mode & 077u) != 0u) {
                close(fd);
                errno = EACCES;
                return 0;
            }
            g_arena_base_fd = dup(fd);
            if (g_arena_base_fd < 0) {
                close(fd);
                return 0;
            }
        }
        next = openat(fd, component, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (next < 0 && errno == ENOENT) {
            if (mkdirat(fd, component, 0700) != 0 && errno != EEXIST) {
                close(fd);
                return 0;
            }
            next = openat(fd, component,
                          O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        }
        if (next < 0 || fstat(next, &st) != 0 || !S_ISDIR(st.st_mode)) {
            if (next >= 0) {
                close(next);
            }
            close(fd);
            if (g_arena_base_fd >= 0) {
                close(g_arena_base_fd);
                g_arena_base_fd = -1;
            }
            return 0;
        }
        close(fd);
        fd = next;
        cursor += length;
    }
    if (fstat(fd, &st) != 0 || st.st_uid != getuid() || (st.st_mode & 077u) != 0u) {
        close(fd);
        close(g_arena_base_fd);
        g_arena_base_fd = -1;
        errno = EACCES;
        return 0;
    }
    g_arena_dir_fd = fd;
    return 1;
}

static const char *csm_internal_os_path_basename(const char *path)
{
    const char *slash = strrchr(path, '/');
    return slash == NULL ? path : slash + 1;
}

static int csm_internal_os_open_file(const char *path, int create, os_file_t *out)
{
    int flags = O_RDWR | O_CLOEXEC | O_NOFOLLOW;
    if (create) {
        flags |= O_CREAT;
    }
    if (g_arena_dir_fd < 0) {
        return 0;
    }
    out->fd = openat(g_arena_dir_fd, csm_internal_os_path_basename(path), flags, 0600);
    return out->fd >= 0;
}

static void csm_internal_os_close_file(os_file_t *f)
{
    if (!OS_FILE_INVALID(*f)) {
        close(f->fd);
        f->fd = -1;
    }
}

static int csm_internal_os_file_size(os_file_t f, uint64_t *size)
{
    struct stat st;
    if (fstat(f.fd, &st) != 0 || st.st_size < 0) {
        return 0;
    }
    *size = (uint64_t)st.st_size;
    return 1;
}

static int csm_internal_os_set_file_size(os_file_t f, uint64_t size)
{
    return ftruncate(f.fd, (off_t)size) == 0;
}

static int csm_internal_os_map_file(os_file_t f, uint64_t length, void **addr)
{
    void *p;
    if (length == 0 || length > (uint64_t)SIZE_MAX) {
        return 0;
    }
    p = mmap(NULL, (size_t)length, PROT_READ | PROT_WRITE, MAP_SHARED, f.fd, 0);
    if (p == MAP_FAILED) {
        return 0;
    }
    *addr = p;
    return 1;
}

static void csm_internal_os_unmap_file(void *addr, uint64_t length)
{
    if (addr != NULL) {
        munmap(addr, (size_t)length);
    }
}

static csm_acquire_result_t csm_internal_os_lock_file(os_file_t f, int exclusive, int nonblock)
{
    int op = exclusive ? LOCK_EX : LOCK_SH;
    int rc;
    if (nonblock) {
        op |= LOCK_NB;
    }
    do {
        rc = flock(f.fd, op);
    } while (rc != 0 && errno == EINTR);
    if (rc == 0) {
        return ACQ_OK;
    }
    if (nonblock && (errno == EWOULDBLOCK || errno == EAGAIN)) {
        return ACQ_BUSY;
    }
    return ACQ_IO;
}

static int csm_internal_os_unlock_file(os_file_t f)
{
    return flock(f.fd, LOCK_UN) == 0;
}

static int csm_internal_os_fd_is_current(int dir_fd, int fd, const char *leaf)
{
    struct stat held;
    struct stat named;
    return fstat(fd, &held) == 0 && held.st_nlink > 0 &&
           fstatat(dir_fd, leaf, &named, AT_SYMLINK_NOFOLLOW) == 0 &&
           held.st_dev == named.st_dev && held.st_ino == named.st_ino;
}

/* True when the locked descriptor still refers to the file currently linked at path. */
static int csm_internal_os_lock_is_current(os_file_t f, const char *path)
{
    return g_arena_dir_fd >= 0 &&
           csm_internal_os_fd_is_current(g_arena_dir_fd, f.fd, csm_internal_os_path_basename(path));
}

static int csm_internal_os_last_error_transient(void)
{
    return errno == ENOENT;
}

static void csm_internal_os_sleep_ms(unsigned ms)
{
    struct timespec ts;
    ts.tv_sec = (time_t)(ms / 1000u);
    ts.tv_nsec = (long)(ms % 1000u) * 1000000L;
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
    }
}

static void csm_internal_os_yield(void)
{
    (void)sched_yield();
}

static int csm_internal_os_delete_file(const char *path)
{
    return g_arena_dir_fd >= 0 &&
           unlinkat(g_arena_dir_fd, csm_internal_os_path_basename(path), 0) == 0;
}

static int csm_internal_os_remove_data_files(const char *dir)
{
    DIR *d;
    struct dirent *ent;
    int ok = 1;
    (void)dir;
    if (g_arena_dir_fd < 0) {
        return 0;
    }
    d = fdopendir(dup(g_arena_dir_fd));
    if (d == NULL) {
        return 0;
    }
    /* The duplicate shares the directory offset left by earlier scans. */
    rewinddir(d);
    while ((ent = readdir(d)) != NULL) {
        size_t len = strlen(ent->d_name);
        if (len == 25u && strncmp(ent->d_name, "data-", 5u) == 0 &&
            strcmp(ent->d_name + 21u, ".bin") == 0) {
            if (unlinkat(g_arena_dir_fd, ent->d_name, 0) != 0 && errno != ENOENT) {
                ok = 0;
            }
        }
    }
    closedir(d);
    return ok;
}

static void csm_internal_os_remove_status_files(const char *dir)
{
    DIR *directory;
    struct dirent *entry;
    (void)dir;
    if (g_arena_dir_fd < 0 || (directory = fdopendir(dup(g_arena_dir_fd))) == NULL) {
        return;
    }
    rewinddir(directory);
    while ((entry = readdir(directory)) != NULL) {
        if (csm_internal_status_file_name(entry->d_name)) {
            unlinkat(g_arena_dir_fd, entry->d_name, 0);
        }
    }
    closedir(directory);
}

static int csm_internal_os_remove_arena_directory(const char *path)
{
    return g_arena_base_fd >= 0 &&
           unlinkat(g_arena_base_fd, csm_internal_os_path_basename(path), AT_REMOVEDIR) == 0;
}

static int csm_internal_os_arena_file_name(const char *name)
{
    size_t i;
    if (csm_internal_status_file_name(name)) {
        return 1;
    }
    if (strcmp(name, "control.bin") == 0 || strcmp(name, "access.lock") == 0 ||
        strcmp(name, "gate.lock") == 0 ||
        strcmp(name, "init.lock") == 0 || strcmp(name, "life.lock") == 0) {
        return 1;
    }
    if (strlen(name) != 25u || strncmp(name, "data-", 5u) != 0 ||
        strcmp(name + 21u, ".bin") != 0) {
        return 0;
    }
    for (i = 5u; i < 21u; i++) {
        if (!((name[i] >= '0' && name[i] <= '9') ||
              (name[i] >= 'a' && name[i] <= 'f'))) {
            return 0;
        }
    }
    return 1;
}

static int csm_internal_os_safe_lock_file(int fd)
{
    struct stat st;
    return fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == getuid() &&
           (st.st_mode & 077u) == 0u;
}

static void csm_internal_os_cleanup_stale_arenas(const char *base, const char *current_leaf)
{
    int base_fd;
    DIR *base_dir;
    struct dirent *entry;
    (void)base;
    if (g_arena_base_fd < 0 || (base_fd = dup(g_arena_base_fd)) < 0) {
        return;
    }
    base_dir = fdopendir(dup(base_fd));
    if (base_dir == NULL) {
        close(base_fd);
        return;
    }
    rewinddir(base_dir);
    while ((entry = readdir(base_dir)) != NULL) {
        int dir_fd;
        int init_fd;
        int life_fd;
        struct stat st;
        DIR *arena_dir;
        struct dirent *file;
        if (!csm_internal_arena_leaf_valid(entry->d_name) || strcmp(entry->d_name, current_leaf) == 0) {
            continue;
        }
        dir_fd = openat(base_fd, entry->d_name,
                        O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (dir_fd < 0 || fstat(dir_fd, &st) != 0 || !S_ISDIR(st.st_mode) ||
            st.st_uid != getuid() || (st.st_mode & 077u) != 0u) {
            if (dir_fd >= 0) {
                close(dir_fd);
            }
            continue;
        }
        init_fd = openat(dir_fd, "init.lock", O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
        life_fd = openat(dir_fd, "life.lock", O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (init_fd < 0 || life_fd < 0 || !csm_internal_os_safe_lock_file(init_fd) ||
            !csm_internal_os_safe_lock_file(life_fd) || flock(init_fd, LOCK_EX | LOCK_NB) != 0) {
            if (init_fd >= 0) {
                close(init_fd);
            }
            if (life_fd >= 0) {
                close(life_fd);
            }
            close(dir_fd);
            continue;
        }
        if (!csm_internal_os_fd_is_current(dir_fd, init_fd, "init.lock") ||
            flock(life_fd, LOCK_EX | LOCK_NB) != 0) {
            flock(init_fd, LOCK_UN);
            close(init_fd);
            close(life_fd);
            close(dir_fd);
            continue;
        }
        arena_dir = fdopendir(dup(dir_fd));
        if (arena_dir != NULL) {
            rewinddir(arena_dir);
            while ((file = readdir(arena_dir)) != NULL) {
                if (csm_internal_os_arena_file_name(file->d_name)) {
                    unlinkat(dir_fd, file->d_name, 0);
                }
            }
            closedir(arena_dir);
        }
        flock(life_fd, LOCK_UN);
        flock(init_fd, LOCK_UN);
        close(life_fd);
        close(init_fd);
        close(dir_fd);
        unlinkat(base_fd, entry->d_name, AT_REMOVEDIR);
    }
    closedir(base_dir);
    close(base_fd);
}

static void csm_internal_os_pin_library(void)
{
}

static uint64_t csm_internal_os_instance_seed(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (uint64_t)ts.tv_sec ^ ((uint64_t)ts.tv_nsec << 32) ^
           ((uint64_t)getpid() << 16) ^ (uint64_t)(uintptr_t)&g_ctx;
}

static uint32_t csm_internal_os_current_pid(void)
{
    return (uint32_t)getpid();
}

static int csm_internal_read_process_status(uint32_t pid, char *name, size_t cap, uint32_t *ppid)
{
    char path[64];
    char line[1024];
    char *open;
    char *close;
    char *p;
    FILE *file;
    snprintf(path, sizeof(path), "/proc/%lu/stat", (unsigned long)pid);
    file = fopen(path, "r");
    if (file == NULL) {
        return 0;
    }
    if (fgets(line, sizeof(line), file) == NULL) {
        fclose(file);
        return 0;
    }
    fclose(file);
    open = strchr(line, '(');
    close = strrchr(line, ')');
    if (open == NULL || close == NULL || close <= open ||
        (size_t)(close - open) >= cap) {
        return 0;
    }
    memcpy(name, open + 1, (size_t)(close - open - 1));
    name[close - open - 1] = '\0';
    p = close + 1;
    while (*p == ' ') {
        p++;
    }
    if (*p != '\0') {
        p++;
    }
    while (*p == ' ') {
        p++;
    }
    *ppid = (uint32_t)strtoul(p, NULL, 10);
    return 1;
}

static uint32_t csm_internal_os_find_labview_pid(void)
{
    uint32_t pid = (uint32_t)getpid();
    int depth;
    for (depth = 0; depth < 32; depth++) {
        char name[64];
        uint32_t parent = 0;
        if (!csm_internal_read_process_status(pid, name, sizeof(name), &parent)) {
            return 0;
        }
        if (csm_internal_process_name_is_labview(name)) {
            return pid;
        }
        if (parent <= 1u || parent == pid) {
            return 0;
        }
        pid = parent;
    }
    return 0;
}

#endif

/* ------------------------------------------------------------------------- */
/*  Small helpers                                                           */
/* ------------------------------------------------------------------------- */

static int csm_internal_arena_name_valid(const char *name)
{
    size_t n;
    if (name == NULL) {
        return 0;
    }
    n = strlen(name);
    return n > 0u && n < CSM_ARENA_NAME_MAX;
}

static uint64_t csm_internal_fnv1a(const char *s)
{
    uint64_t h = CSM_FNV_OFFSET;
    while (*s != '\0') {
        h ^= (unsigned char)*s++;
        h *= CSM_FNV_PRIME;
    }
    return h;
}

static uint64_t csm_internal_splitmix64(uint64_t x)
{
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

static uint32_t g_crc32_table[256];
#if defined(_WIN32)
static INIT_ONCE g_crc32_once = INIT_ONCE_STATIC_INIT;
#else
static pthread_once_t g_crc32_once = PTHREAD_ONCE_INIT;
#endif

static void csm_internal_initialize_crc32_table(void)
{
    size_t i;
    for (i = 0; i < 256u; i++) {
        uint32_t value = (uint32_t)i;
        unsigned bit;
        for (bit = 0; bit < 8u; bit++) {
            value = (value >> 1) ^
                    (0xEDB88320u & (uint32_t)-(int32_t)(value & 1u));
        }
        g_crc32_table[i] = value;
    }
}

#if defined(_WIN32)
static BOOL CALLBACK csm_internal_initialize_crc32_once(PINIT_ONCE once, PVOID parameter, PVOID *context)
{
    (void)once;
    (void)parameter;
    (void)context;
    csm_internal_initialize_crc32_table();
    return TRUE;
}
#endif

static uint32_t csm_internal_crc32_bytes(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
#if defined(_WIN32)
    InitOnceExecuteOnce(&g_crc32_once, csm_internal_initialize_crc32_once, NULL, NULL);
#else
    pthread_once(&g_crc32_once, csm_internal_initialize_crc32_table);
#endif
    for (i = 0; i < len; i++) {
        crc = g_crc32_table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    }
    return ~crc;
}

static void csm_internal_header_seal(csm_header_t *h)
{
    h->crc = csm_internal_crc32_bytes((const unsigned char *)h, offsetof(csm_header_t, crc));
}

static int csm_internal_header_crc_ok(const csm_header_t *h)
{
    uint32_t expected = csm_internal_crc32_bytes((const unsigned char *)h, offsetof(csm_header_t, crc));
    return expected == h->crc;
}

static int csm_internal_header_name_ok(const csm_header_t *h, const char *name)
{
    char stored[CSM_ARENA_NAME_MAX];
    memcpy(stored, h->name, sizeof(stored));
    if (stored[CSM_ARENA_NAME_MAX - 1u] != '\0') {
        return 0;
    }
    return strcmp(stored, name) == 0;
}

static int csm_internal_header_valid(const csm_header_t *h, const char *name)
{
    if (h->magic != CSM_ARENA_MAGIC) {
        return 0;
    }
    if (h->version != CSM_MASSDATA_ABI_VERSION) {
        return 0;
    }
    if (!csm_internal_header_crc_ok(h) || !csm_internal_header_name_ok(h, name)) {
        return 0;
    }
    if (h->capacity == 0u || h->floor > h->write_total) {
        return 0;
    }
    return 1;
}

static int csm_internal_header_unsupported(const csm_header_t *h)
{
    if (h->magic != CSM_ARENA_MAGIC) {
        return 0;
    }
    return h->version != CSM_MASSDATA_ABI_VERSION;
}

static int csm_internal_header_name_conflict(const csm_header_t *h, const char *name)
{
    return h->magic == CSM_ARENA_MAGIC &&
           h->version == CSM_MASSDATA_ABI_VERSION &&
           csm_internal_header_crc_ok(h) && !csm_internal_header_name_ok(h, name);
}

static int csm_internal_parse_u64(const char **pp, uint64_t *out)
{
    const char *p = *pp;
    uint64_t v = 0;
    if (*p < '0' || *p > '9') {
        return 0;
    }
    while (*p >= '0' && *p <= '9') {
        unsigned d = (unsigned)(*p - '0');
        if (v > (UINT64_MAX - d) / 10u) {
            return 0;
        }
        v = v * 10u + d;
        p++;
    }
    *out = v;
    *pp = p;
    return 1;
}

static csm_massdata_status_t csm_internal_parse_argument(const char *argument,
                                            uint64_t *start_out,
                                            uint64_t *size_out)
{
    const char *p;
    uint64_t start;
    uint64_t size;
    if (argument == NULL || start_out == NULL || size_out == NULL) {
        return CSM_MASSDATA_ERR_INVALID_ARG;
    }
    if (strncmp(argument, CSM_PREFIX, sizeof(CSM_PREFIX) - 1u) != 0) {
        return CSM_MASSDATA_ERR_PARSE;
    }
    p = argument + sizeof(CSM_PREFIX) - 1u;
    if (strncmp(p, "Start:", 6u) != 0) {
        return CSM_MASSDATA_ERR_PARSE;
    }
    p += 6;
    if (!csm_internal_parse_u64(&p, &start) || *p != ';') {
        return CSM_MASSDATA_ERR_PARSE;
    }
    p++;
    if (strncmp(p, "Size:", 5u) != 0) {
        return CSM_MASSDATA_ERR_PARSE;
    }
    p += 5;
    if (!csm_internal_parse_u64(&p, &size)) {
        return CSM_MASSDATA_ERR_PARSE;
    }
    *start_out = start;
    *size_out = size;
    return CSM_MASSDATA_OK;
}

/* ------------------------------------------------------------------------- */
/*  Paths and arena lifetime                                                */
/* ------------------------------------------------------------------------- */

static int csm_internal_path_join(char *out, size_t cap, const char *a, const char *b)
{
    int n = snprintf(out, cap, "%s/%s", a, b);
    return n > 0 && (size_t)n < cap;
}

static int csm_internal_build_paths(const char *name, arena_paths_t *p)
{
    char base[1500];
    char runtime[1024];
    char hash[32];
    int runtime_set = csm_internal_os_getenv("CSM_MASSDATA_RUNTIME_DIR", runtime, sizeof(runtime));
    if (runtime_set < 0) {
        return 0;
    }
    if (runtime_set > 0) {
#if defined(_WIN32)
        if (!((runtime[0] != '\0' && runtime[1] == ':' &&
               (runtime[2] == '/' || runtime[2] == '\\')) ||
              (runtime[0] == '\\' && runtime[1] == '\\') ||
              (runtime[0] == '/' && runtime[1] == '/'))) {
            return 0;
        }
#else
        if (runtime[0] != '/') {
            return 0;
        }
#endif
        if (snprintf(base, sizeof(base), "%s", runtime) >= (int)sizeof(base)) {
            return 0;
        }
    } else {
#if defined(_WIN32)
        if (csm_internal_os_getenv("LOCALAPPDATA", base, sizeof(base)) <= 0) {
            return 0;
        }
        {
            DWORD sid = 0;
            char sess[32];
            char dirpart[1200];
            ProcessIdToSessionId(GetCurrentProcessId(), &sid);
            snprintf(sess, sizeof(sess), "/s%lu", (unsigned long)sid);
            if (snprintf(dirpart, sizeof(dirpart), "%s/CSM/MassData%s", base, sess) >=
                (int)sizeof(dirpart)) {
                return 0;
            }
            memcpy(base, dirpart, strlen(dirpart) + 1u);
        }
#else
        {
            uid_t uid = getuid();
            struct stat st;
            const char *root = NULL;
            if (csm_internal_os_getenv("XDG_RUNTIME_DIR", runtime, sizeof(runtime)) > 0) {
                root = runtime[0] == '/' ? runtime : NULL;
            } else if (stat("/dev/shm", &st) == 0 && S_ISDIR(st.st_mode)) {
                root = "/dev/shm";
            } else {
                root = "/tmp";
            }
            if (root == NULL) {
                root = stat("/dev/shm", &st) == 0 && S_ISDIR(st.st_mode)
                           ? "/dev/shm"
                           : "/tmp";
            }
            if (snprintf(base, sizeof(base), "%s/csm-massdata-%lu", root, (unsigned long)uid) >=
                (int)sizeof(base)) {
                return 0;
            }
        }
#endif
    }
    snprintf(hash, sizeof(hash), "%016" PRIx64, csm_internal_fnv1a(name));
    if (snprintf(p->base, sizeof(p->base), "%s", base) >= (int)sizeof(p->base)) {
        return 0;
    }
    if (csm_internal_path_join(p->dir, sizeof(p->dir), base, hash) == 0) {
        return 0;
    }
    if (csm_internal_path_join(p->control, sizeof(p->control), p->dir, "control.bin") == 0) {
        return 0;
    }
    if (csm_internal_path_join(p->access, sizeof(p->access), p->dir, "access.lock") == 0) {
        return 0;
    }
    if (csm_internal_path_join(p->gate, sizeof(p->gate), p->dir, "gate.lock") == 0) {
        return 0;
    }
    if (csm_internal_path_join(p->init, sizeof(p->init), p->dir, "init.lock") == 0) {
        return 0;
    }
    if (csm_internal_path_join(p->life, sizeof(p->life), p->dir, "life.lock") == 0) {
        return 0;
    }
    return 1;
}

static void csm_internal_data_file_path(const arena_paths_t *p, uint64_t gen, char *out, size_t cap)
{
    snprintf(out, cap, "%s/data-%016" PRIx64 ".bin", p->dir, gen);
}

static uint64_t csm_internal_make_instance_id(void)
{
    return csm_internal_splitmix64(csm_internal_os_instance_seed() ^ ((uint64_t)(uintptr_t)&g_ctx));
}

static void csm_internal_fill_header(csm_header_t *h,
                        const char *name,
                        uint64_t gen,
                        uint64_t capacity,
                        uint64_t instance_id)
{
    memset(h, 0, sizeof(*h));
    h->magic = CSM_ARENA_MAGIC;
    h->version = CSM_MASSDATA_ABI_VERSION;
    h->state = 0;
    h->data_gen = gen;
    h->capacity = capacity;
    h->instance_id = instance_id;
    memcpy(h->name, name, strlen(name) + 1u);
}

static void csm_internal_slot_write(void *control, uint32_t slot, const csm_header_t *h)
{
    unsigned char block[CSM_SLOT_SIZE];
    memset(block, 0, sizeof(block));
    memcpy(block, h, sizeof(*h));
    memcpy((unsigned char *)control + (size_t)slot * CSM_SLOT_SIZE, block, sizeof(block));
}

static void csm_internal_publish_header(void *control, csm_header_t *h)
{
    uint32_t active = csm_internal_atomic_load_u32((const unsigned char *)control + CSM_ACTIVE_OFFSET);
    uint32_t target = active <= 1u ? 1u - active : 0u;
    csm_internal_header_seal(h);
    csm_internal_slot_write(control, target, h);
    csm_internal_memory_barrier();
    csm_internal_atomic_store_u32((unsigned char *)control + CSM_ACTIVE_OFFSET, target);
}

static int csm_internal_load_slot(const void *control, uint32_t slot, csm_header_t *h)
{
    if (slot > 1u) {
        return 0;
    }
    memcpy(h, (const unsigned char *)control + (size_t)slot * CSM_SLOT_SIZE, sizeof(*h));
    return 1;
}

static int csm_internal_load_active_header(void *control, csm_header_t *h, uint32_t *slot)
{
    uint32_t active = csm_internal_atomic_load_u32((const unsigned char *)control + CSM_ACTIVE_OFFSET);
    if (active > 1u) {
        return 0;
    }
    csm_internal_load_slot(control, active, h);
    if (slot != NULL) {
        *slot = active;
    }
    return csm_internal_header_valid(h, g_ctx.name);
}

static int csm_internal_load_best_header(void *control,
                            csm_header_t *h,
                            uint32_t *slot,
                            int *active_ok,
                            csm_massdata_status_t *unsupported)
{
    uint32_t active = csm_internal_atomic_load_u32((const unsigned char *)control + CSM_ACTIVE_OFFSET);
    csm_header_t a;
    csm_header_t b;
    int va = 0;
    int vb = 0;
    *unsupported = CSM_MASSDATA_OK;
    if (active <= 1u) {
        csm_internal_load_slot(control, active, &a);
        va = csm_internal_header_valid(&a, g_ctx.name);
        if (va) {
            *h = a;
            *slot = active;
            *active_ok = 1;
            return 1;
        }
        if (csm_internal_header_name_conflict(&a, g_ctx.name)) {
            *unsupported = CSM_MASSDATA_ERR_ARENA_NAME;
            return 0;
        }
        if (csm_internal_header_unsupported(&a)) {
            *unsupported = CSM_MASSDATA_ERR_ABI_MISMATCH;
            return 0;
        }
    }
    csm_internal_load_slot(control, 0u, &a);
    csm_internal_load_slot(control, 1u, &b);
    va = csm_internal_header_valid(&a, g_ctx.name);
    vb = csm_internal_header_valid(&b, g_ctx.name);
    if (csm_internal_header_name_conflict(&a, g_ctx.name) || csm_internal_header_name_conflict(&b, g_ctx.name)) {
        *unsupported = CSM_MASSDATA_ERR_ARENA_NAME;
        return 0;
    }
    if (csm_internal_header_unsupported(&a) || csm_internal_header_unsupported(&b)) {
        *unsupported = CSM_MASSDATA_ERR_ABI_MISMATCH;
        return 0;
    }
    if (!va && !vb) {
        return 0;
    }
    if (va && (!vb || (int32_t)(a.seq - b.seq) >= 0)) {
        *h = a;
        *slot = 0u;
    } else {
        *h = b;
        *slot = 1u;
    }
    *active_ok = 0;
    return 1;
}

static int csm_internal_remove_all_arena_data(const arena_paths_t *p)
{
    csm_internal_os_remove_data_files(p->dir);
    csm_internal_os_delete_file(p->control);
    return 1;
}

static int csm_internal_reset_arena_files(const arena_paths_t *p, size_t capacity, uint64_t *instance_out)
{
    char data_path[2048];
    os_file_t df;
    os_file_t cf;
    void *control = NULL;
    csm_header_t h;
    uint64_t instance = csm_internal_make_instance_id();
    if (capacity == 0u) {
        return 0;
    }
    if (!csm_internal_remove_all_arena_data(p)) {
        return 0;
    }
    csm_internal_data_file_path(p, 1u, data_path, sizeof(data_path));
    if (!csm_internal_os_open_file(data_path, 1, &df)) {
        return 0;
    }
    if (!csm_internal_os_set_file_size(df, capacity)) {
        csm_internal_os_close_file(&df);
        return 0;
    }
    csm_internal_os_close_file(&df);
    if (!csm_internal_os_open_file(p->control, 1, &cf)) {
        return 0;
    }
    if (!csm_internal_os_set_file_size(cf, CSM_CONTROL_SIZE)) {
        csm_internal_os_close_file(&cf);
        return 0;
    }
    if (!csm_internal_os_map_file(cf, CSM_CONTROL_SIZE, &control)) {
        csm_internal_os_close_file(&cf);
        return 0;
    }
    csm_internal_os_close_file(&cf);
    memset(control, 0, CSM_CONTROL_SIZE);
    csm_internal_fill_header(&h, g_ctx.name, 1u, (uint64_t)capacity, instance);
    csm_internal_header_seal(&h);
    csm_internal_slot_write(control, 0u, &h);
    csm_internal_memory_barrier();
    csm_internal_atomic_store_u32((unsigned char *)control + CSM_ACTIVE_OFFSET, 0u);
    csm_internal_os_unmap_file(control, CSM_CONTROL_SIZE);
    if (instance_out != NULL) {
        *instance_out = instance;
    }
    return 1;
}

static void csm_internal_close_life(void)
{
    if (!OS_FILE_INVALID(g_ctx.life)) {
        csm_internal_os_unlock_file(g_ctx.life);
        csm_internal_os_close_file(&g_ctx.life);
    }
}

static int csm_internal_attach_process_status(void)
{
    uint64_t size = 0;
    int first;
    csm_acquire_result_t result;
    g_ctx.status_life = (os_file_t){
#if defined(_WIN32)
        INVALID_HANDLE_VALUE
#else
        -1
#endif
    };
    g_ctx.status_file = g_ctx.status_life;
    g_ctx.status_view = NULL;
    if (snprintf(g_ctx.status_path, sizeof(g_ctx.status_path), "%s/status-%08" PRIx32 ".bin",
                 g_ctx.paths.dir, csm_internal_os_current_pid()) >= (int)sizeof(g_ctx.status_path) ||
        snprintf(g_ctx.status_life_path, sizeof(g_ctx.status_life_path), "%s/status-%08" PRIx32 ".lock",
                 g_ctx.paths.dir, csm_internal_os_current_pid()) >= (int)sizeof(g_ctx.status_life_path) ||
        !csm_internal_os_open_file(g_ctx.status_life_path, 1, &g_ctx.status_life)) {
        return 0;
    }
    result = csm_internal_os_lock_file(g_ctx.status_life, 1, 1);
    first = result == ACQ_OK;
    if (result != ACQ_OK && result != ACQ_BUSY) {
        goto failed;
    }
    if (!csm_internal_os_open_file(g_ctx.status_path, 1, &g_ctx.status_file) ||
        !csm_internal_os_file_size(g_ctx.status_file, &size) ||
        (size < sizeof(csm_process_status_t) &&
         !csm_internal_os_set_file_size(g_ctx.status_file, sizeof(csm_process_status_t))) ||
        !csm_internal_os_map_file(g_ctx.status_file, sizeof(csm_process_status_t), &g_ctx.status_view)) {
        goto failed;
    }
    if (first) {
        memset(g_ctx.status_view, 0, sizeof(csm_process_status_t));
        csm_internal_os_unlock_file(g_ctx.status_life);
    }
    if (csm_internal_os_lock_file(g_ctx.status_life, 0, 0) != ACQ_OK) {
        goto failed;
    }
    return 1;

failed:
    if (g_ctx.status_view != NULL) {
        csm_internal_os_unmap_file(g_ctx.status_view, sizeof(csm_process_status_t));
        g_ctx.status_view = NULL;
    }
    csm_internal_os_close_file(&g_ctx.status_file);
    csm_internal_os_close_file(&g_ctx.status_life);
    return 0;
}

static void csm_internal_status_lock(csm_process_status_t *status)
{
    unsigned spins = 0;
    while (csm_internal_atomic_exchange_u32(&status->lock, 1u) != 0u) {
        if (++spins >= 64u) {
            csm_internal_os_yield();
            spins = 0u;
        }
    }
    csm_internal_memory_barrier();
}

static void csm_internal_status_unlock(csm_process_status_t *status)
{
    csm_internal_memory_barrier();
    csm_internal_atomic_store_u32(&status->lock, 0u);
}

static int csm_internal_record_read_local(uint64_t start, uint64_t size)
{
    csm_process_status_t *status = (csm_process_status_t *)g_ctx.status_view;
    if (status == NULL) {
        return 0;
    }
    csm_internal_status_lock(status);
    status->last_read_start = start;
    status->last_read_size = size;
    csm_internal_status_unlock(status);
    return 1;
}

static int csm_internal_copy_read_status(csm_massdata_operation_t *operation,
                                         const csm_header_t *header)
{
    if (operation != NULL) {
        csm_process_status_t *status = (csm_process_status_t *)g_ctx.status_view;
        uint64_t start;
        uint64_t size;
        if (status == NULL) {
            return 0;
        }
        csm_internal_status_lock(status);
        start = status->last_read_start;
        size = status->last_read_size;
        csm_internal_status_unlock(status);
        operation->start = (int32_t)(start % header->capacity);
        operation->size = (int32_t)size;
        operation->total = (int32_t)header->capacity;
    }
    return 1;
}

/* Drops mappings and lock handles without touching locks held through other handles. */
static void csm_internal_release_process_resources(void)
{
    if (g_ctx.status_view != NULL) {
        csm_internal_os_unmap_file(g_ctx.status_view, sizeof(csm_process_status_t));
        g_ctx.status_view = NULL;
        csm_internal_os_close_file(&g_ctx.status_file);
        csm_internal_os_close_file(&g_ctx.status_life);
    }
    if (g_ctrl_cache.valid) {
        csm_internal_os_unmap_file(g_ctrl_cache.view, CSM_CONTROL_SIZE);
    }
    memset(&g_ctrl_cache, 0, sizeof(g_ctrl_cache));
    if (g_data_cache.valid) {
        csm_internal_os_unmap_file(g_data_cache.view, g_data_cache.length);
    }
    memset(&g_data_cache, 0, sizeof(g_data_cache));
    if (g_access_file_open) {
        csm_internal_os_close_file(&g_access_file);
        csm_internal_os_close_file(&g_gate_file);
        g_access_file_open = 0;
    }
    g_access_readers = 0u;
    g_access_draining = 0;
    g_access_reader_starting = 0;
}

static void csm_internal_detach_at_exit(void)
{
    if (csm_internal_atomic_load_u32(&g_ctx.attached) == 0u) {
        return;
    }
    csm_internal_atomic_store_u32(&g_detaching, 1u);
#if defined(_WIN32)
    /* Other threads are already terminated when the module's exit handlers run. */
    csm_internal_release_process_resources();
#else
    /* Wait for API calls already in progress; new calls observe g_detaching. */
    csm_internal_local_write_lock();
    if (g_ctx.status_view != NULL) {
        csm_internal_os_close_file(&g_ctx.status_life);
    }
#endif
    csm_internal_close_life();
    {
        os_file_t init;
        if (csm_internal_os_open_file(g_ctx.paths.init, 1, &init)) {
            if (csm_internal_os_lock_file(init, 1, 1) == ACQ_OK) {
                os_file_t life;
                os_file_t status_life;
                if (csm_internal_os_lock_is_current(init, g_ctx.paths.init) &&
                    csm_internal_os_open_file(g_ctx.status_life_path, 1, &status_life)) {
                    if (csm_internal_os_lock_file(status_life, 1, 1) == ACQ_OK) {
                        csm_internal_os_delete_file(g_ctx.status_path);
                        csm_internal_os_delete_file(g_ctx.status_life_path);
                        csm_internal_os_unlock_file(status_life);
                    }
                    csm_internal_os_close_file(&status_life);
                }
                if (csm_internal_os_lock_is_current(init, g_ctx.paths.init) &&
                    csm_internal_os_open_file(g_ctx.paths.life, 1, &life)) {
                    if (csm_internal_os_lock_file(life, 1, 1) == ACQ_OK) {
                        csm_internal_remove_all_arena_data(&g_ctx.paths);
                        csm_internal_os_remove_status_files(g_ctx.paths.dir);
                        csm_internal_os_delete_file(g_ctx.paths.access);
                        csm_internal_os_delete_file(g_ctx.paths.gate);
                        csm_internal_os_delete_file(g_ctx.paths.life);
                        csm_internal_os_delete_file(g_ctx.paths.init);
                        csm_internal_os_unlock_file(life);
                        csm_internal_os_close_file(&life);
                        csm_internal_os_unlock_file(init);
                        csm_internal_os_close_file(&init);
                        csm_internal_os_remove_arena_directory(g_ctx.paths.dir);
#if !defined(_WIN32)
                        csm_internal_local_write_unlock();
#endif
                        return;
                    }
                    csm_internal_os_close_file(&life);
                }
                csm_internal_os_unlock_file(init);
            }
            csm_internal_os_close_file(&init);
        }
    }
#if !defined(_WIN32)
    csm_internal_local_write_unlock();
#endif
}

#if !defined(_WIN32)
static pthread_once_t g_fork_handlers_once = PTHREAD_ONCE_INIT;

static void csm_internal_fork_prepare(void)
{
    csm_internal_attach_guard_lock();
    csm_internal_local_write_lock();
    csm_internal_access_guard_lock();
    csm_internal_cache_guard_lock();
}

static void csm_internal_fork_parent(void)
{
    csm_internal_cache_guard_unlock();
    csm_internal_access_guard_unlock();
    csm_internal_local_write_unlock();
    csm_internal_attach_guard_unlock();
}

/* The child shares the parent's open file descriptions; it must reattach with its own. */
static void csm_internal_fork_child(void)
{
    /* glibc ties a write-locked rwlock to the parent's thread id, so the child reinitializes. */
    pthread_mutex_init(&g_attach_guard, NULL);
    (void)csm_internal_initialize_local_lock();
    pthread_mutex_init(&g_local_state_guard, NULL);
    pthread_cond_init(&g_local_state_cond, NULL);
    pthread_mutex_init(&g_access_guard, NULL);
    pthread_cond_init(&g_access_cond, NULL);
    pthread_mutex_init(&g_cache_guard, NULL);
    csm_internal_atomic_store_u32(&g_detaching, 0u);
    csm_internal_atomic_store_u32(&g_local_writer_pending, 0u);
    if (csm_internal_atomic_load_u32(&g_ctx.attached) != 0u) {
        csm_internal_release_process_resources();
        csm_internal_os_close_file(&g_ctx.life);
        g_ctx.keep_name = 1;
        csm_internal_atomic_store_u32(&g_ctx.attached, 0u);
    }
}

static void csm_internal_register_fork_handlers(void)
{
    pthread_atfork(csm_internal_fork_prepare, csm_internal_fork_parent, csm_internal_fork_child);
}
#endif

#define CSM_ATTACH_RETRY      1
#define CSM_ATTACH_ATTEMPTS   200

static csm_massdata_status_t csm_internal_attach_once(void)
{
    os_file_t init;
    os_file_t life;
    csm_acquire_result_t ar;
    int retry;
#if defined(_WIN32)
    if (!csm_internal_os_ensure_dir_tree(g_ctx.paths.dir)) {
        return csm_internal_os_last_error_transient() ? CSM_ATTACH_RETRY : CSM_MASSDATA_ERR_IO;
    }
#else
    if (!csm_internal_os_open_arena_directory(g_ctx.paths.dir)) {
        return csm_internal_os_last_error_transient() ? CSM_ATTACH_RETRY : CSM_MASSDATA_ERR_IO;
    }
#endif
    {
        const char *leaf = strrchr(g_ctx.paths.dir, '/');
        csm_internal_os_cleanup_stale_arenas(g_ctx.paths.base, leaf == NULL ? g_ctx.paths.dir : leaf + 1);
    }
    if (!csm_internal_os_open_file(g_ctx.paths.init, 1, &init)) {
        return csm_internal_os_last_error_transient() ? CSM_ATTACH_RETRY : CSM_MASSDATA_ERR_IO;
    }
    if (csm_internal_os_lock_file(init, 1, 0) != ACQ_OK) {
        csm_internal_os_close_file(&init);
        return CSM_MASSDATA_ERR_IO;
    }
    if (!csm_internal_os_lock_is_current(init, g_ctx.paths.init)) {
        csm_internal_os_unlock_file(init);
        csm_internal_os_close_file(&init);
        return CSM_ATTACH_RETRY;
    }
    if (!csm_internal_os_open_file(g_ctx.paths.life, 1, &life)) {
        retry = csm_internal_os_last_error_transient();
        csm_internal_os_unlock_file(init);
        csm_internal_os_close_file(&init);
        return retry ? CSM_ATTACH_RETRY : CSM_MASSDATA_ERR_IO;
    }
    ar = csm_internal_os_lock_file(life, 1, 1);
    if (ar == ACQ_OK) {
        int ok = csm_internal_reset_arena_files(&g_ctx.paths, g_ctx.default_capacity, NULL);
        csm_internal_os_unlock_file(life);
        if (!ok || csm_internal_os_lock_file(life, 0, 0) != ACQ_OK) {
            csm_internal_os_close_file(&life);
            csm_internal_os_close_file(&init);
            return CSM_MASSDATA_ERR_IO;
        }
    } else if (ar == ACQ_BUSY) {
        if (csm_internal_os_lock_file(life, 0, 0) != ACQ_OK) {
            csm_internal_os_close_file(&life);
            csm_internal_os_close_file(&init);
            return CSM_MASSDATA_ERR_IO;
        }
    } else {
        csm_internal_os_close_file(&life);
        csm_internal_os_close_file(&init);
        return CSM_MASSDATA_ERR_IO;
    }
    if (!csm_internal_attach_process_status()) {
        csm_internal_os_close_file(&life);
        csm_internal_os_close_file(&init);
        return CSM_MASSDATA_ERR_IO;
    }
    csm_internal_os_close_file(&init);
    g_ctx.life = life;
    return CSM_MASSDATA_OK;
}

static csm_massdata_status_t csm_internal_attach_arena(void)
{
    static int exit_handler_registered = 0;
    char name[CSM_ARENA_NAME_MAX];
    csm_massdata_status_t st;
    int attempt;
    if (g_ctx.keep_name) {
        memcpy(name, g_ctx.name, sizeof(name));
    } else {
        int arena_set = csm_internal_os_getenv("CSM_MASSDATA_ARENA", name, sizeof(name));
        if (arena_set < 0) {
            return CSM_MASSDATA_ERR_ARENA_NAME;
        }
        if (arena_set == 0) {
            uint32_t scope = csm_internal_os_find_labview_pid();
            if (scope != 0u) {
                snprintf(name, sizeof(name), "labview-%lu", (unsigned long)scope);
            } else {
                snprintf(name, sizeof(name), "process-%lu",
                         (unsigned long)csm_internal_os_current_pid());
            }
        }
    }
    if (!csm_internal_arena_name_valid(name)) {
        return CSM_MASSDATA_ERR_ARENA_NAME;
    }
    strcpy(g_ctx.name, name);
    g_ctx.default_capacity = CSM_MASSDATA_DEFAULT_CACHE_SIZE;
    if (!csm_internal_build_paths(name, &g_ctx.paths)) {
        return CSM_MASSDATA_ERR_IO;
    }
#if !defined(_WIN32)
    if (!g_local_lock_initialized) {
        if (!csm_internal_initialize_local_lock()) {
            return CSM_MASSDATA_ERR_IO;
        }
        g_local_lock_initialized = 1;
    }
#endif
    for (attempt = 1;; attempt++) {
        st = csm_internal_attach_once();
        if (st != CSM_ATTACH_RETRY) {
            break;
        }
        if (attempt >= CSM_ATTACH_ATTEMPTS) {
            return CSM_MASSDATA_ERR_IO;
        }
        csm_internal_os_sleep_ms(attempt < 10 ? 1u : 10u);
    }
    if (st != CSM_MASSDATA_OK) {
        return st;
    }
    g_ctx.keep_name = 0;
    csm_internal_os_pin_library();
    if (!exit_handler_registered) {
        exit_handler_registered = 1;
        atexit(csm_internal_detach_at_exit);
    }
#if !defined(_WIN32)
    pthread_once(&g_fork_handlers_once, csm_internal_register_fork_handlers);
#endif
    csm_internal_atomic_store_u32(&g_ctx.attached, 1u);
    return CSM_MASSDATA_OK;
}

static csm_massdata_status_t csm_internal_ensure_attached(void)
{
    csm_massdata_status_t st;
    if (csm_internal_atomic_load_u32(&g_detaching) != 0u) {
        return CSM_MASSDATA_ERR_IO;
    }
    if (csm_internal_atomic_load_u32(&g_ctx.attached) != 0u) {
        return CSM_MASSDATA_OK;
    }
    csm_internal_attach_guard_lock();
    if (csm_internal_atomic_load_u32(&g_detaching) != 0u) {
        csm_internal_attach_guard_unlock();
        return CSM_MASSDATA_ERR_IO;
    }
    if (csm_internal_atomic_load_u32(&g_ctx.attached) == 0u) {
        st = csm_internal_attach_arena();
        if (st != CSM_MASSDATA_OK) {
            csm_internal_attach_guard_unlock();
            return st;
        }
    }
    csm_internal_attach_guard_unlock();
    return CSM_MASSDATA_OK;
}

static csm_massdata_status_t csm_internal_enter_read(void)
{
    csm_massdata_status_t st = csm_internal_ensure_attached();
    if (st != CSM_MASSDATA_OK) {
        return st;
    }
    csm_internal_local_read_lock();
    if (csm_internal_atomic_load_u32(&g_detaching) != 0u) {
        csm_internal_local_read_unlock();
        return CSM_MASSDATA_ERR_IO;
    }
    return CSM_MASSDATA_OK;
}

static csm_massdata_status_t csm_internal_enter_write(void)
{
    csm_massdata_status_t st = csm_internal_ensure_attached();
    if (st != CSM_MASSDATA_OK) {
        return st;
    }
    csm_internal_local_write_lock();
    if (csm_internal_atomic_load_u32(&g_detaching) != 0u) {
        csm_internal_local_write_unlock();
        return CSM_MASSDATA_ERR_IO;
    }
    return CSM_MASSDATA_OK;
}

/* ------------------------------------------------------------------------- */
/*  Locking operations                                                      */
/* ------------------------------------------------------------------------- */

typedef struct access_guard_s {
    int locked;
    int exclusive;
} access_guard_t;

static int csm_internal_open_access_files(void)
{
    if (g_access_file_open) {
        return 1;
    }
    if (!csm_internal_os_open_file(g_ctx.paths.access, 1, &g_access_file)) {
        return 0;
    }
    if (!csm_internal_os_open_file(g_ctx.paths.gate, 1, &g_gate_file)) {
        csm_internal_os_close_file(&g_access_file);
        return 0;
    }
    g_access_file_open = 1;
    return 1;
}

/*
 * Writers hold the gate lock exclusively while waiting for the access lock. Readers pass the
 * gate before taking or joining the process's shared access lock, so waiting writers are not
 * starved. Blocking OS lock waits run outside access_guard so releasing an access lock never
 * waits on another thread's OS lock acquisition. The local rwlock keeps local writers exclusive
 * with local readers; reader group start is serialized by g_access_reader_starting.
 */
static csm_massdata_status_t csm_internal_acquire_access(int exclusive, access_guard_t *g)
{
    csm_acquire_result_t r;
    g->locked = 0;
    g->exclusive = exclusive;
    csm_internal_access_guard_lock();
    for (;;) {
        if (!csm_internal_open_access_files()) {
            csm_internal_access_guard_unlock();
            return CSM_MASSDATA_ERR_IO;
        }
        if (exclusive) {
            if (g_access_readers > 0u || g_access_reader_starting) {
                csm_internal_access_guard_wait();
                continue;
            }
            csm_internal_access_guard_unlock();
            if (csm_internal_os_lock_file(g_gate_file, 1, 0) != ACQ_OK) {
                return CSM_MASSDATA_ERR_IO;
            }
            r = csm_internal_os_lock_file(g_access_file, 1, 0);
            csm_internal_os_unlock_file(g_gate_file);
            if (r != ACQ_OK) {
                return CSM_MASSDATA_ERR_IO;
            }
            break;
        }
        if (g_access_readers > 0u) {
            if (!g_access_draining) {
                r = csm_internal_os_lock_file(g_gate_file, 0, 1);
                if (r == ACQ_OK) {
                    csm_internal_os_unlock_file(g_gate_file);
                    g_access_readers++;
                    csm_internal_access_guard_unlock();
                    g->locked = 1;
                    return CSM_MASSDATA_OK;
                }
                if (r != ACQ_BUSY) {
                    csm_internal_access_guard_unlock();
                    return CSM_MASSDATA_ERR_IO;
                }
                g_access_draining = 1;
            }
            csm_internal_access_guard_wait();
            continue;
        }
        if (g_access_reader_starting) {
            csm_internal_access_guard_wait();
            continue;
        }
        g_access_reader_starting = 1;
        csm_internal_access_guard_unlock();
        if (csm_internal_os_lock_file(g_gate_file, 0, 0) != ACQ_OK) {
            csm_internal_access_guard_lock();
            g_access_reader_starting = 0;
            csm_internal_access_guard_notify_all();
            csm_internal_access_guard_unlock();
            return CSM_MASSDATA_ERR_IO;
        }
        r = csm_internal_os_lock_file(g_access_file, 0, 0);
        csm_internal_os_unlock_file(g_gate_file);
        csm_internal_access_guard_lock();
        g_access_reader_starting = 0;
        csm_internal_access_guard_notify_all();
        if (r != ACQ_OK) {
            csm_internal_access_guard_unlock();
            return CSM_MASSDATA_ERR_IO;
        }
        g_access_draining = 0;
        g_access_readers = 1u;
        csm_internal_access_guard_unlock();
        break;
    }
    g->locked = 1;
    return CSM_MASSDATA_OK;
}

static void csm_internal_release_access(access_guard_t *g)
{
    if (g->locked) {
        csm_internal_access_guard_lock();
        if (g->exclusive) {
            csm_internal_os_unlock_file(g_access_file);
        } else if (g_access_readers > 0u) {
            g_access_readers--;
            if (g_access_readers == 0u) {
                csm_internal_os_unlock_file(g_access_file);
                csm_internal_access_guard_notify_all();
            }
        }
        g->locked = 0;
        csm_internal_access_guard_unlock();
    }
}

/* ------------------------------------------------------------------------- */
/*  Control and data mappings                                               */
/* ------------------------------------------------------------------------- */

typedef struct control_map_s {
    os_file_t file;
    void *view;
    int mapped;
} control_map_t;

static csm_massdata_status_t csm_internal_map_control(int create, control_map_t *m)
{
    os_file_t file;
    uint64_t size = 0;
    int size_ok;
    m->mapped = 0;
    csm_internal_cache_guard_lock();
    if (!g_ctrl_cache.valid) {
        void *view = NULL;
        if (!csm_internal_os_open_file(g_ctx.paths.control, create, &file)) {
            csm_internal_cache_guard_unlock();
            return CSM_MASSDATA_ERR_IO;
        }
        size_ok = csm_internal_os_file_size(file, &size);
        if (!size_ok) {
            csm_internal_os_close_file(&file);
            csm_internal_cache_guard_unlock();
            return CSM_MASSDATA_ERR_IO;
        }
        if (size < CSM_CONTROL_SIZE) {
            if (!create) {
                csm_internal_os_close_file(&file);
                csm_internal_cache_guard_unlock();
                return CSM_MASSDATA_ERR_IO;
            }
            if (!csm_internal_os_set_file_size(file, CSM_CONTROL_SIZE)) {
                csm_internal_os_close_file(&file);
                csm_internal_cache_guard_unlock();
                return CSM_MASSDATA_ERR_IO;
            }
        }
        if (!csm_internal_os_map_file(file, CSM_CONTROL_SIZE, &view)) {
            csm_internal_os_close_file(&file);
            csm_internal_cache_guard_unlock();
            return CSM_MASSDATA_ERR_IO;
        }
        csm_internal_os_close_file(&file);
        if (size < CSM_CONTROL_SIZE) {
            memset(view, 0, CSM_CONTROL_SIZE);
        }
        g_ctrl_cache.view = view;
        g_ctrl_cache.valid = 1;
        g_ctrl_cache.refs = 0;
    }
    g_ctrl_cache.refs++;
    m->view = g_ctrl_cache.view;
    m->mapped = 1;
    csm_internal_cache_guard_unlock();
    return CSM_MASSDATA_OK;
}

static void csm_internal_unmap_control(control_map_t *m)
{
    if (m->mapped) {
        csm_internal_cache_guard_lock();
        if (g_ctrl_cache.refs > 0) {
            g_ctrl_cache.refs--;
        }
        csm_internal_cache_guard_unlock();
        m->mapped = 0;
    }
}

typedef struct data_map_s {
    void *view;
    int mapped;
} data_map_t;

static csm_massdata_status_t csm_internal_map_data(const csm_header_t *h, data_map_t *m)
{
    char path[2048];
    os_file_t file;
    uint64_t size = 0;
    void *view = NULL;
    m->mapped = 0;
    if (h->capacity > (uint64_t)SIZE_MAX) {
        return CSM_MASSDATA_ERR_CACHE_TOO_SMALL;
    }
    csm_internal_cache_guard_lock();
    if (g_data_cache.valid && g_data_cache.generation == h->data_gen &&
        g_data_cache.length == h->capacity) {
        g_data_cache.refs++;
        m->view = g_data_cache.view;
        m->mapped = 1;
        csm_internal_cache_guard_unlock();
        return CSM_MASSDATA_OK;
    }
    if (g_data_cache.valid && g_data_cache.refs > 0) {
        csm_internal_cache_guard_unlock();
        return CSM_MASSDATA_ERR_IO;
    }
    if (g_data_cache.valid) {
        csm_internal_os_unmap_file(g_data_cache.view, g_data_cache.length);
        g_data_cache.valid = 0;
        g_data_cache.view = NULL;
    }
    csm_internal_data_file_path(&g_ctx.paths, h->data_gen, path, sizeof(path));
    if (!csm_internal_os_open_file(path, 0, &file)) {
        csm_internal_cache_guard_unlock();
        return CSM_MASSDATA_ERR_IO;
    }
    if (!csm_internal_os_file_size(file, &size) || size != h->capacity) {
        csm_internal_os_close_file(&file);
        csm_internal_cache_guard_unlock();
        return CSM_MASSDATA_ERR_IO;
    }
    if (!csm_internal_os_map_file(file, h->capacity, &view)) {
        csm_internal_os_close_file(&file);
        csm_internal_cache_guard_unlock();
        return CSM_MASSDATA_ERR_IO;
    }
    csm_internal_os_close_file(&file);
    g_data_cache.view = view;
    g_data_cache.generation = h->data_gen;
    g_data_cache.length = h->capacity;
    g_data_cache.valid = 1;
    g_data_cache.refs = 1;
    m->view = view;
    m->mapped = 1;
    csm_internal_cache_guard_unlock();
    return CSM_MASSDATA_OK;
}

static void csm_internal_unmap_data(data_map_t *m)
{
    if (m->mapped) {
        csm_internal_cache_guard_lock();
        if (g_data_cache.refs > 0) {
            g_data_cache.refs--;
        }
        csm_internal_cache_guard_unlock();
        m->mapped = 0;
    }
}

static int csm_internal_data_cache_is_current(const csm_header_t *h)
{
    int current;
    csm_internal_cache_guard_lock();
    current = g_data_cache.valid && g_data_cache.generation == h->data_gen &&
              g_data_cache.length == h->capacity;
    csm_internal_cache_guard_unlock();
    return current;
}

static void csm_internal_evict_data_cache(void)
{
    csm_internal_cache_guard_lock();
    if (g_data_cache.valid && g_data_cache.refs == 0) {
        csm_internal_os_unmap_file(g_data_cache.view, g_data_cache.length);
        g_data_cache.view = NULL;
        g_data_cache.valid = 0;
    }
    csm_internal_cache_guard_unlock();
}

static int csm_internal_data_file_is_valid(const csm_header_t *h)
{
    char path[2048];
    os_file_t f;
    uint64_t size = 0;
    int ok;
    csm_internal_data_file_path(&g_ctx.paths, h->data_gen, path, sizeof(path));
    if (!csm_internal_os_open_file(path, 0, &f)) {
        return 0;
    }
    ok = csm_internal_os_file_size(f, &size) && size == h->capacity;
    csm_internal_os_close_file(&f);
    return ok;
}

/* ------------------------------------------------------------------------- */
/*  Recovery                                                                */
/* ------------------------------------------------------------------------- */

static csm_massdata_status_t csm_internal_recover_exclusive(control_map_t *ctrl, csm_header_t *out)
{
    csm_header_t h = {0};
    uint32_t source_slot = 1u;
    int active_ok = 0;
    csm_massdata_status_t unsupported = CSM_MASSDATA_OK;
    int have = csm_internal_load_best_header(ctrl->view, &h, &source_slot, &active_ok, &unsupported);
    (void)source_slot;
    if (!have && unsupported != CSM_MASSDATA_OK) {
        return unsupported;
    }
    if (!have) {
        char data_path[2048];
        uint64_t instance = csm_internal_make_instance_id();
        uint64_t gen = csm_internal_splitmix64(instance) & 0x7FFFFFFFFFFFFFFFull;
        os_file_t df;
        if (gen == 0u) {
            gen = 1u;
        }
        csm_internal_data_file_path(&g_ctx.paths, gen, data_path, sizeof(data_path));
        if (!csm_internal_os_open_file(data_path, 1, &df)) {
            return CSM_MASSDATA_ERR_IO;
        }
        if (!csm_internal_os_set_file_size(df, g_ctx.default_capacity)) {
            csm_internal_os_close_file(&df);
            return CSM_MASSDATA_ERR_IO;
        }
        csm_internal_os_close_file(&df);
        memset(ctrl->view, 0, CSM_CONTROL_SIZE);
        csm_internal_fill_header(&h, g_ctx.name, gen, (uint64_t)g_ctx.default_capacity, instance);
        csm_internal_header_seal(&h);
        csm_internal_slot_write(ctrl->view, 0u, &h);
        csm_internal_memory_barrier();
        csm_internal_atomic_store_u32((unsigned char *)ctrl->view + CSM_ACTIVE_OFFSET, 0u);
        *out = h;
        return CSM_MASSDATA_OK;
    }
    if (active_ok && h.state == 0u && csm_internal_data_file_is_valid(&h)) {
        *out = h;
        return CSM_MASSDATA_OK;
    }
    {
        uint64_t total = h.write_total;
        uint64_t capacity = h.capacity;
        uint64_t gen = h.data_gen;
        uint64_t pending_floor = 0u;
        int interrupted_write = h.state != 0u;
        int data_valid;
        if (capacity == 0u) {
            capacity = (uint64_t)g_ctx.default_capacity;
        }
        if (h.state != 0u) {
            uint64_t pending_end = h.pending_start;
            if (h.pending_size > UINT64_MAX - pending_end) {
                pending_end = UINT64_MAX;
            } else {
                pending_end += h.pending_size;
            }
            if (h.pending_start > total) {
                total = h.pending_start;
            }
            pending_floor = pending_end > capacity ? pending_end - capacity : 0u;
        }
        data_valid = csm_internal_data_file_is_valid(&h);
        if (!data_valid) {
            char data_path[2048];
            os_file_t df;
            gen = h.data_gen + 1u;
            while (gen == 0u) {
                gen++;
            }
            csm_internal_data_file_path(&g_ctx.paths, gen, data_path, sizeof(data_path));
            if (!csm_internal_os_open_file(data_path, 1, &df)) {
                return CSM_MASSDATA_ERR_IO;
            }
            if (!csm_internal_os_set_file_size(df, capacity)) {
                csm_internal_os_close_file(&df);
                return CSM_MASSDATA_ERR_IO;
            }
            csm_internal_os_close_file(&df);
        }
        h.state = 0u;
        h.data_gen = gen;
        h.capacity = capacity;
        if (interrupted_write && data_valid) {
            if (h.floor < pending_floor) {
                h.floor = pending_floor;
            }
            h.write_total = total;
        } else {
            h.floor = total < UINT64_MAX ? total + 1u : total;
            h.write_total = h.floor;
        }
        h.pending_start = 0u;
        h.pending_size = 0u;
        h.seq++;
        h.magic = CSM_ARENA_MAGIC;
        h.version = CSM_MASSDATA_ABI_VERSION;
        memcpy(h.name, g_ctx.name, strlen(g_ctx.name) + 1u);
        csm_internal_publish_header(ctrl->view, &h);
        *out = h;
        return CSM_MASSDATA_OK;
    }
}

static csm_massdata_status_t csm_internal_ensure_clean_exclusive(control_map_t *ctrl, csm_header_t *h)
{
    csm_massdata_status_t st;
    csm_header_t tmp;
    uint32_t slot = 0;
    st = csm_internal_map_control(1, ctrl);
    if (st != CSM_MASSDATA_OK) {
        return st;
    }
    if (csm_internal_load_active_header(ctrl->view, &tmp, &slot) && tmp.state == 0u &&
        (csm_internal_data_cache_is_current(&tmp) || csm_internal_data_file_is_valid(&tmp))) {
        *h = tmp;
        return CSM_MASSDATA_OK;
    }
    st = csm_internal_recover_exclusive(ctrl, h);
    if (st != CSM_MASSDATA_OK) {
        csm_internal_unmap_control(ctrl);
    }
    return st;
}

/* ------------------------------------------------------------------------- */
/*  Public operations                                                       */
/* ------------------------------------------------------------------------- */

static csm_massdata_status_t csm_internal_encode_data(const void *data,
                                         size_t data_size,
                                         const char *data_type,
                                         char *argument,
                                         size_t argument_cap)
{
    access_guard_t guard;
    control_map_t ctrl;
    data_map_t data_map = {0};
    csm_header_t h = {0};
    csm_header_t pending;
    csm_header_t committed;
    csm_massdata_status_t st;
    uint64_t start;
    uint64_t new_total;
    uint64_t new_floor;
    size_t offset;
    size_t first_run;
    char local_arg[CSM_MASSDATA_MAX_ARGUMENT_LEN * 4u];
    int written;

    if (argument == NULL || argument_cap == 0u) {
        return CSM_MASSDATA_ERR_INVALID_ARG;
    }
    if (data_size > 0u && data == NULL) {
        return CSM_MASSDATA_ERR_INVALID_ARG;
    }
    st = csm_internal_enter_write();
    if (st != CSM_MASSDATA_OK) {
        return st;
    }
    st = csm_internal_acquire_access(1, &guard);
    if (st != CSM_MASSDATA_OK) {
        csm_internal_local_write_unlock();
        return st;
    }
    st = csm_internal_ensure_clean_exclusive(&ctrl, &h);
    if (st != CSM_MASSDATA_OK) {
        csm_internal_release_access(&guard);
        csm_internal_local_write_unlock();
        return st;
    }
    if ((uint64_t)data_size > h.capacity) {
        csm_internal_unmap_control(&ctrl);
        csm_internal_release_access(&guard);
        csm_internal_local_write_unlock();
        return CSM_MASSDATA_ERR_CACHE_TOO_SMALL;
    }
    st = csm_internal_map_data(&h, &data_map);
    if (st != CSM_MASSDATA_OK) {
        csm_internal_unmap_control(&ctrl);
        csm_internal_release_access(&guard);
        csm_internal_local_write_unlock();
        return st;
    }
    start = h.write_total;
    if (data_size > 0u && start > UINT64_MAX - (uint64_t)data_size) {
        csm_internal_unmap_data(&data_map);
        csm_internal_unmap_control(&ctrl);
        csm_internal_release_access(&guard);
        csm_internal_local_write_unlock();
        return CSM_MASSDATA_ERR_NO_MEMORY;
    }
    offset = (size_t)(start % h.capacity);
    if (data_type != NULL) {
        written = snprintf(local_arg, sizeof(local_arg),
                           CSM_PREFIX "Start:%" PRIu64 ";Size:%" PRIu64 ";DataType:%s",
                           (uint64_t)offset, (uint64_t)data_size, data_type);
    } else {
        written = snprintf(local_arg, sizeof(local_arg),
                           CSM_PREFIX "Start:%" PRIu64 ";Size:%" PRIu64,
                           (uint64_t)offset, (uint64_t)data_size);
    }
    if (written < 0 || (size_t)written >= sizeof(local_arg) ||
        (size_t)written >= argument_cap) {
        csm_internal_unmap_data(&data_map);
        csm_internal_unmap_control(&ctrl);
        csm_internal_release_access(&guard);
        csm_internal_local_write_unlock();
        return CSM_MASSDATA_ERR_BUFFER_TOO_SMALL;
    }
    pending = h;
    pending.state = 1u;
    pending.seq++;
    pending.pending_start = start;
    pending.pending_size = (uint64_t)data_size;
    csm_internal_publish_header(ctrl.view, &pending);
    csm_internal_memory_barrier();
    if (data_size > 0u) {
        first_run = (size_t)h.capacity - offset;
        if (data_size <= first_run) {
            memcpy((unsigned char *)data_map.view + offset, data, data_size);
        } else {
            memcpy((unsigned char *)data_map.view + offset, data, first_run);
            memcpy(data_map.view, (const unsigned char *)data + first_run, data_size - first_run);
        }
    }
    csm_internal_memory_barrier();
    new_total = start + (uint64_t)data_size;
    new_floor = new_total > h.capacity ? new_total - h.capacity : 0u;
    if (new_floor < h.floor) {
        new_floor = h.floor;
    }
    committed = h;
    committed.state = 0u;
    committed.seq = pending.seq + 1u;
    committed.write_total = new_total;
    committed.floor = new_floor;
    committed.pending_start = 0u;
    committed.pending_size = 0u;
    committed.last_write_start = start;
    committed.last_write_size = (uint64_t)data_size;
    csm_internal_publish_header(ctrl.view, &committed);
    csm_internal_unmap_data(&data_map);
    csm_internal_unmap_control(&ctrl);
    csm_internal_release_access(&guard);
    csm_internal_local_write_unlock();
    memcpy(argument, local_arg, (size_t)written + 1u);
    return CSM_MASSDATA_OK;
}

csm_massdata_status_t CSM_ConfigMassDataParameterCacheSize(int32_t size, int32_t reset)
{
    access_guard_t guard;
    control_map_t ctrl;
    csm_header_t h;
    csm_header_t next;
    csm_massdata_status_t st;
    char data_path[2048];
    os_file_t df;
    uint64_t gen;
    uint64_t floor;
    uint64_t old_gen;
    int do_reset = reset != 0;

    if (size <= 0 || (uint64_t)size > CSM_MAX_CAPACITY) {
        return CSM_MASSDATA_ERR_INVALID_ARG;
    }
    st = csm_internal_enter_write();
    if (st != CSM_MASSDATA_OK) {
        return st;
    }
    st = csm_internal_acquire_access(1, &guard);
    if (st != CSM_MASSDATA_OK) {
        csm_internal_local_write_unlock();
        return st;
    }
    st = csm_internal_ensure_clean_exclusive(&ctrl, &h);
    if (st != CSM_MASSDATA_OK) {
        csm_internal_release_access(&guard);
        csm_internal_local_write_unlock();
        return st;
    }
    if (!do_reset && (uint64_t)size == h.capacity) {
        csm_internal_unmap_control(&ctrl);
        csm_internal_release_access(&guard);
        csm_internal_local_write_unlock();
        return CSM_MASSDATA_OK;
    }
    if (!do_reset && h.write_total == UINT64_MAX) {
        csm_internal_unmap_control(&ctrl);
        csm_internal_release_access(&guard);
        csm_internal_local_write_unlock();
        return CSM_MASSDATA_ERR_NO_MEMORY;
    }
    gen = h.data_gen + 1u;
    if (gen == 0u) {
        gen = 1u;
    }
    csm_internal_data_file_path(&g_ctx.paths, gen, data_path, sizeof(data_path));
    if (!csm_internal_os_open_file(data_path, 1, &df)) {
        csm_internal_unmap_control(&ctrl);
        csm_internal_release_access(&guard);
        csm_internal_local_write_unlock();
        return CSM_MASSDATA_ERR_IO;
    }
    if (!csm_internal_os_set_file_size(df, (uint64_t)size)) {
        csm_internal_os_close_file(&df);
        csm_internal_unmap_control(&ctrl);
        csm_internal_release_access(&guard);
        csm_internal_local_write_unlock();
        return CSM_MASSDATA_ERR_NO_MEMORY;
    }
    csm_internal_os_close_file(&df);
    old_gen = h.data_gen;
    floor = do_reset ? 0u : h.write_total + 1u;
    next = h;
    next.seq++;
    next.data_gen = gen;
    next.capacity = (uint64_t)size;
    next.floor = floor;
    next.write_total = floor;
    next.pending_start = 0u;
    next.pending_size = 0u;
    next.last_read_start = 0u;
    next.last_read_size = 0u;
    next.last_write_start = 0u;
    next.last_write_size = 0u;
    next.state = 0u;
    csm_internal_publish_header(ctrl.view, &next);
    st = csm_internal_record_read_local(0u, 0u) ? CSM_MASSDATA_OK : CSM_MASSDATA_ERR_IO;
    csm_internal_evict_data_cache();
    if (old_gen != gen) {
        char old_path[2048];
        csm_internal_data_file_path(&g_ctx.paths, old_gen, old_path, sizeof(old_path));
        csm_internal_os_delete_file(old_path);
    }
    csm_internal_unmap_control(&ctrl);
    csm_internal_release_access(&guard);
    csm_internal_local_write_unlock();
    return st;
}

csm_massdata_status_t CSM_ConvertMassDataToArgument(const void *data,
                                                    size_t data_size,
                                                    char *argument,
                                                    size_t argument_cap)
{
    return csm_internal_encode_data(data, data_size, NULL, argument, argument_cap);
}

csm_massdata_status_t CSM_ConvertMassDataToArgumentWithDataType(const void *data,
                                                                size_t data_size,
                                                                const char *data_type,
                                                                char *argument,
                                                                size_t argument_cap)
{
    if (data_type == NULL) {
        return CSM_MASSDATA_ERR_INVALID_ARG;
    }
    return csm_internal_encode_data(data, data_size, data_type, argument, argument_cap);
}

csm_massdata_status_t CSM_ConvertArgumentToMassData(const char *argument,
                                                    void *data,
                                                    size_t data_cap,
                                                    size_t *data_size_out)
{
    uint64_t start;
    uint64_t size;
    csm_massdata_status_t st;
    access_guard_t guard;
    control_map_t ctrl;
    data_map_t data_map = {0};
    csm_header_t h = {0};
    csm_massdata_status_t map_status = CSM_MASSDATA_OK;
    int recovered_exclusive = 0;

    if (data_size_out == NULL) {
        return CSM_MASSDATA_ERR_INVALID_ARG;
    }
    if (argument != NULL && argument[0] == '\0') {
        *data_size_out = 0u;
        return CSM_MASSDATA_OK;
    }
    if (csm_sim_is_argument(argument)) {
        char type[32];
        csm_sim_config_t config;
        st = csm_sim_extract_type(argument, type, sizeof(type));
        if (st != CSM_MASSDATA_OK) return st;
        st = csm_sim_parse(argument, type, &config);
        if (st != CSM_MASSDATA_OK) return st;
        return csm_internal_simulate_massdata(&config, data, data_cap, data_size_out);
    }
    st = csm_internal_parse_argument(argument, &start, &size);
    if (st != CSM_MASSDATA_OK) {
        return st;
    }
    if (size > (uint64_t)SIZE_MAX) {
        return CSM_MASSDATA_ERR_PARSE;
    }
    if (size > 0u && data == NULL) {
        return CSM_MASSDATA_ERR_INVALID_ARG;
    }
    *data_size_out = (size_t)size;
    if (size > (uint64_t)data_cap) {
        return CSM_MASSDATA_ERR_BUFFER_TOO_SMALL;
    }
    for (;;) {
        int exclusive = recovered_exclusive;
        if (!exclusive) {
            st = csm_internal_enter_read();
            if (st != CSM_MASSDATA_OK) {
                return st;
            }
            st = csm_internal_acquire_access(0, &guard);
            if (st != CSM_MASSDATA_OK) {
                csm_internal_local_read_unlock();
                return st;
            }
            st = csm_internal_map_control(0, &ctrl);
            if (st == CSM_MASSDATA_OK &&
                (!csm_internal_load_active_header(ctrl.view, &h, NULL) || h.state != 0u)) {
                csm_internal_unmap_control(&ctrl);
                st = CSM_MASSDATA_ERR_IO;
            }
            if (st == CSM_MASSDATA_OK) {
                map_status = csm_internal_map_data(&h, &data_map);
                if (map_status == CSM_MASSDATA_ERR_CACHE_TOO_SMALL) {
                    csm_internal_unmap_control(&ctrl);
                    csm_internal_release_access(&guard);
                    csm_internal_local_read_unlock();
                    return map_status;
                }
            }
            if (st != CSM_MASSDATA_OK || map_status != CSM_MASSDATA_OK) {
                if (st == CSM_MASSDATA_OK) {
                    csm_internal_unmap_control(&ctrl);
                }
                csm_internal_release_access(&guard);
                csm_internal_local_read_unlock();
                recovered_exclusive = 1;
                continue;
            }
        } else {
            st = csm_internal_enter_write();
            if (st != CSM_MASSDATA_OK) {
                return st;
            }
            st = csm_internal_acquire_access(1, &guard);
            if (st != CSM_MASSDATA_OK) {
                csm_internal_local_write_unlock();
                return st;
            }
            st = csm_internal_ensure_clean_exclusive(&ctrl, &h);
            if (st != CSM_MASSDATA_OK) {
                csm_internal_release_access(&guard);
                csm_internal_local_write_unlock();
                return st;
            }
            map_status = csm_internal_map_data(&h, &data_map);
            if (map_status != CSM_MASSDATA_OK) {
                csm_internal_unmap_control(&ctrl);
                csm_internal_release_access(&guard);
                csm_internal_local_write_unlock();
                return map_status;
            }
        }
        if (size > h.capacity || start >= h.capacity) {
            csm_internal_unmap_data(&data_map);
            csm_internal_unmap_control(&ctrl);
            csm_internal_release_access(&guard);
            if (exclusive) {
                csm_internal_local_write_unlock();
            } else {
                csm_internal_local_read_unlock();
            }
            return CSM_MASSDATA_ERR_INVALID_ARG;
        }
        if (size > 0u) {
            size_t offset = (size_t)start;
            size_t first_run = (size_t)h.capacity - offset;
            if ((size_t)size <= first_run) {
                memcpy(data, (const unsigned char *)data_map.view + offset, (size_t)size);
            } else {
                memcpy(data, (const unsigned char *)data_map.view + offset, first_run);
                memcpy((unsigned char *)data + first_run,
                       data_map.view, (size_t)size - first_run);
            }
        }
        csm_internal_unmap_data(&data_map);
        csm_internal_unmap_control(&ctrl);
        csm_internal_release_access(&guard);
        st = csm_internal_record_read_local(start, size) ? CSM_MASSDATA_OK : CSM_MASSDATA_ERR_IO;
        if (exclusive) {
            csm_internal_local_write_unlock();
        } else {
            csm_internal_local_read_unlock();
        }
        break;
    }
    return st;
}

static csm_massdata_status_t csm_internal_simulate_massdata(const csm_sim_config_t *parameters,
                                                             void *data,
                                                             size_t data_cap,
                                                             size_t *data_size_out)
{
    csm_massdata_status_t st;
    size_t size;
    if (parameters == NULL || data_size_out == NULL ||
        (data == NULL && data_cap != 0u)) return CSM_MASSDATA_ERR_INVALID_ARG;
    st = csm_sim_validate(parameters);
    if (st != CSM_MASSDATA_OK) return st;
    size = (parameters->type == CSM_SIM_WAVEFORM ? 57u : 4u) +
           (size_t)parameters->count * csm_sim_element_size(parameters->type);
    *data_size_out = size;
    if (data_cap < size) return CSM_MASSDATA_ERR_BUFFER_TOO_SMALL;
    csm_sim_generate(parameters, (unsigned char *)data);
    return CSM_MASSDATA_OK;
}

csm_massdata_status_t CSM_MassDataResolveArgument(const char *argument, size_t *data_size_out,
                                                  uint8_t *is_simulated_out)
{
    uint64_t start;
    uint64_t size;
    csm_massdata_status_t st;
    access_guard_t guard;
    control_map_t ctrl;
    csm_header_t h;
    int attempt;

    if (data_size_out == NULL) {
        return CSM_MASSDATA_ERR_INVALID_ARG;
    }
    if (argument != NULL && argument[0] == '\0') {
        *data_size_out = 0u;
        if (is_simulated_out != NULL) {
            *is_simulated_out = 0u;
        }
        return CSM_MASSDATA_OK;
    }
    if (csm_sim_is_argument(argument)) {
        st = CSM_ConvertArgumentToMassData(argument, NULL, 0u, data_size_out);
        if (st == CSM_MASSDATA_ERR_BUFFER_TOO_SMALL) {
            if (is_simulated_out != NULL) {
                *is_simulated_out = 1u;
            }
            return CSM_MASSDATA_OK;
        }
        return st;
    }
    st = csm_internal_parse_argument(argument, &start, &size);
    if (st != CSM_MASSDATA_OK) {
        return st;
    }
    if (size > (uint64_t)SIZE_MAX) {
        return CSM_MASSDATA_ERR_PARSE;
    }
    for (attempt = 0; attempt < 2; attempt++) {
        int exclusive = attempt != 0;
        st = exclusive ? csm_internal_enter_write() : csm_internal_enter_read();
        if (st != CSM_MASSDATA_OK) {
            return st;
        }
        st = csm_internal_acquire_access(exclusive ? 1 : 0, &guard);
        if (st != CSM_MASSDATA_OK) {
            if (exclusive) {
                csm_internal_local_write_unlock();
            } else {
                csm_internal_local_read_unlock();
            }
            return st;
        }
        if (exclusive) {
            st = csm_internal_ensure_clean_exclusive(&ctrl, &h);
            if (st != CSM_MASSDATA_OK) {
                csm_internal_release_access(&guard);
                csm_internal_local_write_unlock();
                return st;
            }
        } else {
            st = csm_internal_map_control(0, &ctrl);
            if (st != CSM_MASSDATA_OK) {
                csm_internal_release_access(&guard);
                csm_internal_local_read_unlock();
                continue;
            }
            if (!csm_internal_load_active_header(ctrl.view, &h, NULL) || h.state != 0u) {
                csm_internal_unmap_control(&ctrl);
                csm_internal_release_access(&guard);
                csm_internal_local_read_unlock();
                continue;
            }
        }
        if (size > h.capacity || start >= h.capacity) {
            csm_internal_unmap_control(&ctrl);
            csm_internal_release_access(&guard);
            if (exclusive) {
                csm_internal_local_write_unlock();
            } else {
                csm_internal_local_read_unlock();
            }
            return CSM_MASSDATA_ERR_INVALID_ARG;
        }
        *data_size_out = (size_t)size;
        if (is_simulated_out != NULL) {
            *is_simulated_out = 0u;
        }
        csm_internal_unmap_control(&ctrl);
        csm_internal_release_access(&guard);
        if (exclusive) {
            csm_internal_local_write_unlock();
        } else {
            csm_internal_local_read_unlock();
        }
        return CSM_MASSDATA_OK;
    }
    return CSM_MASSDATA_ERR_IO;
}

csm_massdata_status_t CSM_MassDataDataTypeString(const char *argument,
                                                 char *argument_dup,
                                                 size_t argument_dup_cap,
                                                 char *data_type,
                                                 size_t data_type_cap)
{
    const char *type_start;
    const char *type_end;
    size_t type_len;
    if (argument == NULL || data_type == NULL || data_type_cap == 0u) {
        return CSM_MASSDATA_ERR_INVALID_ARG;
    }
    type_start = strstr(argument, "DataType:");
    if (type_start != NULL) {
        type_start += sizeof("DataType:") - 1u;
        type_end = strchr(type_start, ';');
        type_len = type_end == NULL ? strlen(type_start) : (size_t)(type_end - type_start);
    } else {
        type_start = "";
        type_len = 0u;
    }
    if (type_len >= data_type_cap) {
        return CSM_MASSDATA_ERR_BUFFER_TOO_SMALL;
    }
    if (argument_dup != NULL) {
        size_t len = strlen(argument);
        if (len + 1u > argument_dup_cap) {
            return CSM_MASSDATA_ERR_BUFFER_TOO_SMALL;
        }
        memcpy(argument_dup, argument, len + 1u);
    }
    memmove(data_type, type_start, type_len);
    data_type[type_len] = '\0';
    return CSM_MASSDATA_OK;
}

csm_massdata_status_t CSM_MassDataParameterStatus(csm_massdata_operation_t *active_read,
                                                  csm_massdata_operation_t *active_write,
                                                  int32_t *cache_size)
{
    access_guard_t guard;
    control_map_t ctrl;
    csm_header_t h;
    csm_massdata_status_t st;
    st = csm_internal_enter_read();
    if (st != CSM_MASSDATA_OK) {
        return st;
    }
    st = csm_internal_acquire_access(0, &guard);
    if (st != CSM_MASSDATA_OK) {
        csm_internal_local_read_unlock();
        return st;
    }
    if (csm_internal_map_control(0, &ctrl) != CSM_MASSDATA_OK ||
        !csm_internal_load_active_header(ctrl.view, &h, NULL) || h.state != 0u) {
        if (ctrl.mapped) {
            csm_internal_unmap_control(&ctrl);
        }
        csm_internal_release_access(&guard);
        csm_internal_local_read_unlock();
        st = csm_internal_enter_write();
        if (st != CSM_MASSDATA_OK) {
            return st;
        }
        st = csm_internal_acquire_access(1, &guard);
        if (st == CSM_MASSDATA_OK) {
            st = csm_internal_ensure_clean_exclusive(&ctrl, &h);
            if (st == CSM_MASSDATA_OK) {
                if (!csm_internal_copy_read_status(active_read, &h)) {
                    st = CSM_MASSDATA_ERR_IO;
                }
                if (active_write != NULL) {
                    active_write->start = (int32_t)(h.last_write_start % h.capacity);
                    active_write->size = (int32_t)h.last_write_size;
                    active_write->total = (int32_t)h.capacity;
                }
                if (cache_size != NULL) {
                    *cache_size = (int32_t)h.capacity;
                }
                csm_internal_unmap_control(&ctrl);
            }
            csm_internal_release_access(&guard);
        }
        csm_internal_local_write_unlock();
        return st;
    }
    if (!csm_internal_copy_read_status(active_read, &h)) {
        st = CSM_MASSDATA_ERR_IO;
    }
    if (active_write != NULL) {
        active_write->start = (int32_t)(h.last_write_start % h.capacity);
        active_write->size = (int32_t)h.last_write_size;
        active_write->total = (int32_t)h.capacity;
    }
    if (cache_size != NULL) {
        *cache_size = (int32_t)h.capacity;
    }
    csm_internal_unmap_control(&ctrl);
    csm_internal_release_access(&guard);
    csm_internal_local_read_unlock();
    return st;
}

csm_massdata_status_t CSM_MassDataGetArenaInfo(uint64_t *capacity,
                                               uint64_t *generation,
                                               uint64_t *write_total,
                                               uint64_t *oldest,
                                               uint64_t *instance_id)
{
    access_guard_t guard;
    control_map_t ctrl;
    csm_header_t h;
    csm_massdata_status_t st = csm_internal_enter_read();
    if (st != CSM_MASSDATA_OK) {
        return st;
    }
    st = csm_internal_acquire_access(0, &guard);
    if (st != CSM_MASSDATA_OK) {
        csm_internal_local_read_unlock();
        return st;
    }
    st = csm_internal_map_control(0, &ctrl);
    if (st == CSM_MASSDATA_OK && csm_internal_load_active_header(ctrl.view, &h, NULL) && h.state == 0u) {
        if (capacity != NULL) {
            *capacity = h.capacity;
        }
        if (generation != NULL) {
            *generation = h.data_gen;
        }
        if (write_total != NULL) {
            *write_total = h.write_total;
        }
        if (oldest != NULL) {
            *oldest = h.floor;
        }
        if (instance_id != NULL) {
            *instance_id = h.instance_id;
        }
        csm_internal_unmap_control(&ctrl);
        csm_internal_release_access(&guard);
        csm_internal_local_read_unlock();
        return CSM_MASSDATA_OK;
    }
    if (st == CSM_MASSDATA_OK) {
        csm_internal_unmap_control(&ctrl);
    }
    csm_internal_release_access(&guard);
    csm_internal_local_read_unlock();
    st = csm_internal_enter_write();
    if (st != CSM_MASSDATA_OK) {
        return st;
    }
    st = csm_internal_acquire_access(1, &guard);
    if (st == CSM_MASSDATA_OK) {
        st = csm_internal_ensure_clean_exclusive(&ctrl, &h);
        if (st == CSM_MASSDATA_OK) {
            if (capacity != NULL) {
                *capacity = h.capacity;
            }
            if (generation != NULL) {
                *generation = h.data_gen;
            }
            if (write_total != NULL) {
                *write_total = h.write_total;
            }
            if (oldest != NULL) {
                *oldest = h.floor;
            }
            if (instance_id != NULL) {
                *instance_id = h.instance_id;
            }
            csm_internal_unmap_control(&ctrl);
        }
        csm_internal_release_access(&guard);
    }
    csm_internal_local_write_unlock();
    return st;
}

uint32_t CSM_MassDataGetAbiVersion(void)
{
    return CSM_MASSDATA_ABI_VERSION;
}
