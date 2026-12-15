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
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#endif

#define CSM_ARENA_MAGIC          0x41534D43u
#define CSM_CONTROL_SIZE         4096u
#define CSM_SLOT_SIZE            512u
#define CSM_ACTIVE_OFFSET        1024u
#define CSM_ARENA_NAME_MAX       128u
#define CSM_FNV_OFFSET           1469598103934665603ull
#define CSM_FNV_PRIME            1099511628211ull
#define CSM_MAX_CAPACITY_32      ((uint64_t)(size_t)-1)

#define CSM_PREFIX               "<MassData>"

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
    char dir[1900];
    char control[2048];
    char access[2048];
    char init[2048];
    char life[2048];
} arena_paths_t;

typedef struct csm_context_s {
    int attached;
    char name[CSM_ARENA_NAME_MAX];
    arena_paths_t paths;
    os_file_t life;
    size_t default_capacity;
} csm_context_t;

static csm_context_t g_ctx;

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
static void drop_mapping_caches(void);
static void evict_data_cache(void);
static int data_cache_is_current(const csm_header_t *h);

#if defined(_WIN32)
static SRWLOCK g_attach_guard = SRWLOCK_INIT;
static SRWLOCK g_local_lock = SRWLOCK_INIT;
static SRWLOCK g_cache_guard = SRWLOCK_INIT;
#else
static pthread_mutex_t g_attach_guard = PTHREAD_MUTEX_INITIALIZER;
static pthread_rwlock_t g_local_lock = PTHREAD_RWLOCK_INITIALIZER;
static pthread_mutex_t g_cache_guard = PTHREAD_MUTEX_INITIALIZER;
#endif

static void cache_guard_lock(void)
{
#if defined(_WIN32)
    AcquireSRWLockExclusive(&g_cache_guard);
#else
    pthread_mutex_lock(&g_cache_guard);
#endif
}

static void cache_guard_unlock(void)
{
#if defined(_WIN32)
    ReleaseSRWLockExclusive(&g_cache_guard);
#else
    pthread_mutex_unlock(&g_cache_guard);
#endif
}

static void local_read_lock(void)
{
#if defined(_WIN32)
    AcquireSRWLockShared(&g_local_lock);
#else
    pthread_rwlock_rdlock(&g_local_lock);
#endif
}

static void local_read_unlock(void)
{
#if defined(_WIN32)
    ReleaseSRWLockShared(&g_local_lock);
#else
    pthread_rwlock_unlock(&g_local_lock);
#endif
}

static void local_write_lock(void)
{
#if defined(_WIN32)
    AcquireSRWLockExclusive(&g_local_lock);
#else
    pthread_rwlock_wrlock(&g_local_lock);
#endif
}

static void local_write_unlock(void)
{
#if defined(_WIN32)
    ReleaseSRWLockExclusive(&g_local_lock);
#else
    pthread_rwlock_unlock(&g_local_lock);
#endif
}

static void attach_guard_lock(void)
{
#if defined(_WIN32)
    AcquireSRWLockExclusive(&g_attach_guard);
#else
    pthread_mutex_lock(&g_attach_guard);
#endif
}

static void attach_guard_unlock(void)
{
#if defined(_WIN32)
    ReleaseSRWLockExclusive(&g_attach_guard);
#else
    pthread_mutex_unlock(&g_attach_guard);
#endif
}

static int ascii_equal_ci(const char *a, const char *b)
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

static int process_name_is_labview(const char *name)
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
    if (len > 4u && ascii_equal_ci(base + len - 4u, ".exe")) {
        len -= 4u;
    }
    if (len != 7u) {
        return 0;
    }
    {
        char trial[8];
        memcpy(trial, base, 7u);
        trial[7] = '\0';
        return ascii_equal_ci(trial, "labview");
    }
}

static void memory_barrier(void)
{
#if defined(_WIN32)
    MemoryBarrier();
#else
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}

static uint32_t atomic_load_u32(const void *addr)
{
#if defined(_WIN32)
    return (uint32_t)InterlockedCompareExchange((volatile LONG *)addr, 0, 0);
#else
    return __atomic_load_n((const uint32_t *)addr, __ATOMIC_ACQUIRE);
#endif
}

static void atomic_store_u32(void *addr, uint32_t value)
{
#if defined(_WIN32)
    InterlockedExchange((volatile LONG *)addr, (LONG)value);
#else
    __atomic_store_n((uint32_t *)addr, value, __ATOMIC_RELEASE);
#endif
}

/* ------------------------------------------------------------------------- */
/*  Platform file, mapping and locking                                      */
/* ------------------------------------------------------------------------- */

#if defined(_WIN32)
static int utf8_to_wide(const char *s, wchar_t *out, int cap)
{
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, out, cap);
    return n > 0;
}

static int wide_to_utf8(const wchar_t *s, char *out, int cap)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, s, -1, out, cap, NULL, NULL);
    return n > 0;
}

static int os_getenv(const char *name, char *out, size_t cap)
{
    wchar_t wname[128];
    wchar_t wvalue[1024];
    DWORD n;
    if (!utf8_to_wide(name, wname, (int)(sizeof(wname) / sizeof(wname[0])))) {
        return 0;
    }
    n = GetEnvironmentVariableW(wname, wvalue, (DWORD)(sizeof(wvalue) / sizeof(wvalue[0])));
    if (n == 0 || n >= sizeof(wvalue) / sizeof(wvalue[0])) {
        return 0;
    }
    if (!wide_to_utf8(wvalue, out, (int)cap)) {
        return 0;
    }
    return 1;
}

static int os_ensure_dir_tree(const char *path)
{
    wchar_t wpath[1024];
    size_t i;
    size_t len;
    if (!utf8_to_wide(path, wpath, (int)(sizeof(wpath) / sizeof(wpath[0])))) {
        return 0;
    }
    len = wcslen(wpath);
    for (i = 3; i <= len; i++) {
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

static int os_open_file(const char *path, int create, os_file_t *out)
{
    wchar_t wpath[1024];
    DWORD disposition = create ? OPEN_ALWAYS : OPEN_EXISTING;
    if (!utf8_to_wide(path, wpath, (int)(sizeof(wpath) / sizeof(wpath[0])))) {
        return 0;
    }
    out->handle = CreateFileW(wpath, GENERIC_READ | GENERIC_WRITE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, disposition, FILE_ATTRIBUTE_NORMAL, NULL);
    return out->handle != INVALID_HANDLE_VALUE;
}

static void os_close_file(os_file_t *f)
{
    if (!OS_FILE_INVALID(*f)) {
        CloseHandle(f->handle);
        f->handle = INVALID_HANDLE_VALUE;
    }
}

static int os_file_size(os_file_t f, uint64_t *size)
{
    LARGE_INTEGER n;
    if (!GetFileSizeEx(f.handle, &n) || n.QuadPart < 0) {
        return 0;
    }
    *size = (uint64_t)n.QuadPart;
    return 1;
}

static int os_set_file_size(os_file_t f, uint64_t size)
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

static int os_map_file(os_file_t f, uint64_t length, void **addr)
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

static void os_unmap_file(void *addr, uint64_t length)
{
    (void)length;
    if (addr != NULL) {
        UnmapViewOfFile(addr);
    }
}

static csm_acquire_result_t os_lock_file(os_file_t f, int exclusive, int nonblock)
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

static int os_unlock_file(os_file_t f)
{
    OVERLAPPED ov;
    memset(&ov, 0, sizeof(ov));
    return UnlockFileEx(f.handle, 0, 1, 0, &ov) != 0;
}

static int os_delete_file(const char *path)
{
    wchar_t wpath[1024];
    if (!utf8_to_wide(path, wpath, (int)(sizeof(wpath) / sizeof(wpath[0])))) {
        return 0;
    }
    return DeleteFileW(wpath) != 0;
}

static int os_remove_data_files(const char *dir)
{
    wchar_t wpattern[1024];
    WIN32_FIND_DATAW data;
    HANDLE h;
    char pattern[1900];
    char path[2048];
    if (snprintf(pattern, sizeof(pattern), "%s/data-*.bin", dir) >= (int)sizeof(pattern)) {
        return 0;
    }
    if (!utf8_to_wide(pattern, wpattern, (int)(sizeof(wpattern) / sizeof(wpattern[0])))) {
        return 0;
    }
    h = FindFirstFileW(wpattern, &data);
    if (h == INVALID_HANDLE_VALUE) {
        return GetLastError() == ERROR_FILE_NOT_FOUND;
    }
    do {
        char name[1024];
        if (!wide_to_utf8(data.cFileName, name, (int)sizeof(name))) {
            continue;
        }
        if (snprintf(path, sizeof(path), "%s/%s", dir, name) < (int)sizeof(path)) {
            os_delete_file(path);
        }
    } while (FindNextFileW(h, &data));
    FindClose(h);
    return 1;
}

static void os_pin_library(void)
{
    HMODULE module = NULL;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                       GET_MODULE_HANDLE_EX_FLAG_PIN,
                       (LPCWSTR)&os_pin_library, &module);
}

static uint64_t os_instance_seed(void)
{
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    return (uint64_t)q.QuadPart ^ ((uint64_t)GetCurrentProcessId() << 32) ^
           (uint64_t)(uintptr_t)&g_ctx;
}

static uint32_t os_current_pid(void)
{
    return (uint32_t)GetCurrentProcessId();
}

static uint32_t os_find_labview_pid(void)
{
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    DWORD pid;
    int depth;
    uint32_t found = 0;
    if (snapshot == INVALID_HANDLE_VALUE) {
        return 0;
    }
    pid = GetCurrentProcessId();
    for (depth = 0; depth < 32; depth++) {
        PROCESSENTRY32 entry;
        BOOL ok;
        int exists = 0;
        entry.dwSize = (DWORD)sizeof(entry);
        ok = Process32First(snapshot, &entry);
        while (ok) {
            if (entry.th32ProcessID == pid) {
                exists = 1;
                if (process_name_is_labview(entry.szExeFile)) {
                    found = (uint32_t)pid;
                }
                break;
            }
            ok = Process32Next(snapshot, &entry);
        }
        if (!exists || found != 0u) {
            break;
        }
        if (entry.th32ParentProcessID == 0u || entry.th32ParentProcessID == pid) {
            break;
        }
        pid = entry.th32ParentProcessID;
    }
    CloseHandle(snapshot);
    return found;
}

#else

static int os_getenv(const char *name, char *out, size_t cap)
{
    const char *v = getenv(name);
    size_t n;
    if (v == NULL) {
        return 0;
    }
    n = strlen(v);
    if (n >= cap) {
        return 0;
    }
    memcpy(out, v, n + 1u);
    return 1;
}

static int os_mkdir_one(const char *path)
{
    if (mkdir(path, 0700) == 0) {
        return 1;
    }
    return errno == EEXIST;
}

static int os_ensure_dir_tree(const char *path)
{
    char temp[1900];
    size_t i;
    size_t len;
    if (strlen(path) >= sizeof(temp)) {
        return 0;
    }
    strcpy(temp, path);
    len = strlen(temp);
    for (i = 1; i <= len; i++) {
        if (temp[i] == '/' || temp[i] == '\0') {
            char saved = temp[i];
            temp[i] = '\0';
            if (!os_mkdir_one(temp)) {
                return 0;
            }
            temp[i] = saved;
        }
    }
    return 1;
}

static int os_open_file(const char *path, int create, os_file_t *out)
{
    int flags = O_RDWR | O_CLOEXEC;
    if (create) {
        flags |= O_CREAT;
    }
    out->fd = open(path, flags, 0600);
    return out->fd >= 0;
}

static void os_close_file(os_file_t *f)
{
    if (!OS_FILE_INVALID(*f)) {
        close(f->fd);
        f->fd = -1;
    }
}

static int os_file_size(os_file_t f, uint64_t *size)
{
    struct stat st;
    if (fstat(f.fd, &st) != 0 || st.st_size < 0) {
        return 0;
    }
    *size = (uint64_t)st.st_size;
    return 1;
}

static int os_set_file_size(os_file_t f, uint64_t size)
{
    return ftruncate(f.fd, (off_t)size) == 0;
}

static int os_map_file(os_file_t f, uint64_t length, void **addr)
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

static void os_unmap_file(void *addr, uint64_t length)
{
    if (addr != NULL) {
        munmap(addr, (size_t)length);
    }
}

static csm_acquire_result_t os_lock_file(os_file_t f, int exclusive, int nonblock)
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

static int os_unlock_file(os_file_t f)
{
    return flock(f.fd, LOCK_UN) == 0;
}

static int os_delete_file(const char *path)
{
    return unlink(path) == 0;
}

static int os_remove_data_files(const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *ent;
    int ok = 1;
    if (d == NULL) {
        return 0;
    }
    while ((ent = readdir(d)) != NULL) {
        if (strncmp(ent->d_name, "data-", 5) == 0 && strstr(ent->d_name, ".bin") != NULL) {
            char path[2048];
            if (snprintf(path, sizeof(path), "%s/%s", dir, ent->d_name) < (int)sizeof(path)) {
                unlink(path);
            } else {
                ok = 0;
            }
        }
    }
    closedir(d);
    return ok;
}

static void os_pin_library(void)
{
}

static uint64_t os_instance_seed(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (uint64_t)ts.tv_sec ^ ((uint64_t)ts.tv_nsec << 32) ^
           ((uint64_t)getpid() << 16) ^ (uint64_t)(uintptr_t)&g_ctx;
}

static uint32_t os_current_pid(void)
{
    return (uint32_t)getpid();
}

static int read_process_status(uint32_t pid, char *name, size_t cap, uint32_t *ppid)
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

static uint32_t os_find_labview_pid(void)
{
    uint32_t pid = (uint32_t)getpid();
    int depth;
    for (depth = 0; depth < 32; depth++) {
        char name[64];
        uint32_t parent = 0;
        if (!read_process_status(pid, name, sizeof(name), &parent)) {
            return 0;
        }
        if (process_name_is_labview(name)) {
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

static int arena_name_valid(const char *name)
{
    size_t n;
    if (name == NULL) {
        return 0;
    }
    n = strlen(name);
    return n > 0u && n < CSM_ARENA_NAME_MAX;
}

static uint64_t fnv1a(const char *s)
{
    uint64_t h = CSM_FNV_OFFSET;
    while (*s != '\0') {
        h ^= (unsigned char)*s++;
        h *= CSM_FNV_PRIME;
    }
    return h;
}

static uint64_t splitmix64(uint64_t x)
{
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

static uint32_t crc32_bytes(const unsigned char *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    for (i = 0; i < len; i++) {
        unsigned bit;
        crc ^= (uint32_t)data[i];
        for (bit = 0; bit < 8u; bit++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)-(int32_t)(crc & 1u));
        }
    }
    return ~crc;
}

static void header_seal(csm_header_t *h)
{
    h->crc = crc32_bytes((const unsigned char *)h, offsetof(csm_header_t, crc));
}

static int header_crc_ok(const csm_header_t *h)
{
    uint32_t expected = crc32_bytes((const unsigned char *)h, offsetof(csm_header_t, crc));
    return expected == h->crc;
}

static int header_name_ok(const csm_header_t *h, const char *name)
{
    char stored[CSM_ARENA_NAME_MAX];
    memcpy(stored, h->name, sizeof(stored));
    if (stored[CSM_ARENA_NAME_MAX - 1u] != '\0') {
        return 0;
    }
    return strcmp(stored, name) == 0;
}

static int header_valid(const csm_header_t *h, const char *name)
{
    if (h->magic != CSM_ARENA_MAGIC) {
        return 0;
    }
    if (h->version != CSM_MASSDATA_ABI_VERSION) {
        return 0;
    }
    if (!header_crc_ok(h) || !header_name_ok(h, name)) {
        return 0;
    }
    if (h->capacity == 0u || h->floor > h->write_total) {
        return 0;
    }
    return 1;
}

static int header_unsupported(const csm_header_t *h, const char *name)
{
    if (h->magic != CSM_ARENA_MAGIC) {
        return 0;
    }
    if (!header_name_ok(h, name)) {
        return 0;
    }
    return h->version != CSM_MASSDATA_ABI_VERSION;
}

static int parse_u64(const char **pp, uint64_t *out)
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

static csm_massdata_status_t parse_argument(const char *argument,
                                            uint64_t *start_out,
                                            uint64_t *size_out,
                                            char *data_type,
                                            size_t data_type_cap)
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
    if (!parse_u64(&p, &start) || *p != ';') {
        return CSM_MASSDATA_ERR_PARSE;
    }
    p++;
    if (strncmp(p, "Size:", 5u) != 0) {
        return CSM_MASSDATA_ERR_PARSE;
    }
    p += 5;
    if (!parse_u64(&p, &size)) {
        return CSM_MASSDATA_ERR_PARSE;
    }
    if (data_type != NULL && data_type_cap > 0u) {
        data_type[0] = '\0';
    }
    if (*p == '\0') {
        *start_out = start;
        *size_out = size;
        return CSM_MASSDATA_OK;
    }
    if (*p != ';') {
        return CSM_MASSDATA_ERR_PARSE;
    }
    p++;
    if (strncmp(p, "DataType:", 9u) != 0) {
        return CSM_MASSDATA_ERR_PARSE;
    }
    p += 9;
    if (strpbrk(p, ";<>") != NULL) {
        return CSM_MASSDATA_ERR_PARSE;
    }
    if (data_type != NULL && data_type_cap > 0u) {
        size_t len = strlen(p);
        if (len + 1u > data_type_cap) {
            return CSM_MASSDATA_ERR_BUFFER_TOO_SMALL;
        }
        memcpy(data_type, p, len + 1u);
    }
    *start_out = start;
    *size_out = size;
    return CSM_MASSDATA_OK;
}

/* ------------------------------------------------------------------------- */
/*  Paths and arena lifetime                                                */
/* ------------------------------------------------------------------------- */

static int path_join(char *out, size_t cap, const char *a, const char *b)
{
    int n = snprintf(out, cap, "%s/%s", a, b);
    return n > 0 && (size_t)n < cap;
}

static int build_paths(const char *name, arena_paths_t *p)
{
    char base[1500];
    char runtime[1024];
    char hash[32];
    if (os_getenv("CSM_MASSDATA_RUNTIME_DIR", runtime, sizeof(runtime)) && runtime[0] != '\0') {
        if (snprintf(base, sizeof(base), "%s", runtime) >= (int)sizeof(base)) {
            return 0;
        }
    } else {
#if defined(_WIN32)
        if (!os_getenv("LOCALAPPDATA", base, sizeof(base)) || base[0] == '\0') {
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
            if (os_getenv("XDG_RUNTIME_DIR", runtime, sizeof(runtime)) && runtime[0] != '\0') {
                root = runtime;
            } else if (stat("/dev/shm", &st) == 0 && S_ISDIR(st.st_mode)) {
                root = "/dev/shm";
            } else {
                root = "/tmp";
            }
            if (snprintf(base, sizeof(base), "%s/csm-massdata-%lu", root, (unsigned long)uid) >=
                (int)sizeof(base)) {
                return 0;
            }
        }
#endif
    }
    snprintf(hash, sizeof(hash), "%016" PRIx64, fnv1a(name));
    if (path_join(p->dir, sizeof(p->dir), base, hash) == 0) {
        return 0;
    }
    if (path_join(p->control, sizeof(p->control), p->dir, "control.bin") == 0) {
        return 0;
    }
    if (path_join(p->access, sizeof(p->access), p->dir, "access.lock") == 0) {
        return 0;
    }
    if (path_join(p->init, sizeof(p->init), p->dir, "init.lock") == 0) {
        return 0;
    }
    if (path_join(p->life, sizeof(p->life), p->dir, "life.lock") == 0) {
        return 0;
    }
    return 1;
}

static void data_file_path(const arena_paths_t *p, uint64_t gen, char *out, size_t cap)
{
    snprintf(out, cap, "%s/data-%016" PRIx64 ".bin", p->dir, gen);
}

static uint64_t make_instance_id(void)
{
    return splitmix64(os_instance_seed() ^ ((uint64_t)(uintptr_t)&g_ctx));
}

static void fill_header(csm_header_t *h,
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

static void slot_write(void *control, uint32_t slot, const csm_header_t *h)
{
    unsigned char block[CSM_SLOT_SIZE];
    memset(block, 0, sizeof(block));
    memcpy(block, h, sizeof(*h));
    memcpy((unsigned char *)control + (size_t)slot * CSM_SLOT_SIZE, block, sizeof(block));
}

static void publish_header(void *control, csm_header_t *h)
{
    uint32_t active = atomic_load_u32((const unsigned char *)control + CSM_ACTIVE_OFFSET);
    uint32_t target = active <= 1u ? 1u - active : 0u;
    header_seal(h);
    slot_write(control, target, h);
    memory_barrier();
    atomic_store_u32((unsigned char *)control + CSM_ACTIVE_OFFSET, target);
}

static int load_slot(const void *control, uint32_t slot, csm_header_t *h)
{
    if (slot > 1u) {
        return 0;
    }
    memcpy(h, (const unsigned char *)control + (size_t)slot * CSM_SLOT_SIZE, sizeof(*h));
    return 1;
}

static int load_active_header(void *control, csm_header_t *h, uint32_t *slot)
{
    uint32_t active = atomic_load_u32((const unsigned char *)control + CSM_ACTIVE_OFFSET);
    if (active > 1u) {
        return 0;
    }
    load_slot(control, active, h);
    if (slot != NULL) {
        *slot = active;
    }
    return header_valid(h, g_ctx.name);
}

static int load_best_header(void *control,
                            csm_header_t *h,
                            uint32_t *slot,
                            int *active_ok,
                            csm_massdata_status_t *unsupported)
{
    uint32_t active = atomic_load_u32((const unsigned char *)control + CSM_ACTIVE_OFFSET);
    csm_header_t a;
    csm_header_t b;
    int va = 0;
    int vb = 0;
    *unsupported = CSM_MASSDATA_OK;
    if (active <= 1u) {
        load_slot(control, active, &a);
        va = header_valid(&a, g_ctx.name);
        if (va) {
            *h = a;
            *slot = active;
            *active_ok = 1;
            return 1;
        }
        if (header_unsupported(&a, g_ctx.name)) {
            *unsupported = CSM_MASSDATA_ERR_ABI_MISMATCH;
            return 0;
        }
    }
    load_slot(control, 0u, &a);
    load_slot(control, 1u, &b);
    va = header_valid(&a, g_ctx.name);
    vb = header_valid(&b, g_ctx.name);
    if (header_unsupported(&a, g_ctx.name) || header_unsupported(&b, g_ctx.name)) {
        *unsupported = CSM_MASSDATA_ERR_ABI_MISMATCH;
        return 0;
    }
    if (!va && !vb) {
        return 0;
    }
    if (va && (!vb || a.seq >= b.seq)) {
        *h = a;
        *slot = 0u;
    } else {
        *h = b;
        *slot = 1u;
    }
    *active_ok = 0;
    return 1;
}

static int remove_all_arena_data(const arena_paths_t *p)
{
    os_remove_data_files(p->dir);
    os_delete_file(p->control);
    return 1;
}

static int reset_arena_files(const arena_paths_t *p, size_t capacity, uint64_t *instance_out)
{
    char data_path[2048];
    os_file_t df;
    os_file_t cf;
    void *control = NULL;
    csm_header_t h;
    uint64_t instance = make_instance_id();
    if (capacity == 0u) {
        return 0;
    }
    if (!remove_all_arena_data(p)) {
        return 0;
    }
    data_file_path(p, 1u, data_path, sizeof(data_path));
    if (!os_open_file(data_path, 1, &df)) {
        return 0;
    }
    if (!os_set_file_size(df, capacity)) {
        os_close_file(&df);
        return 0;
    }
    os_close_file(&df);
    if (!os_open_file(p->control, 1, &cf)) {
        return 0;
    }
    if (!os_set_file_size(cf, CSM_CONTROL_SIZE)) {
        os_close_file(&cf);
        return 0;
    }
    if (!os_map_file(cf, CSM_CONTROL_SIZE, &control)) {
        os_close_file(&cf);
        return 0;
    }
    os_close_file(&cf);
    memset(control, 0, CSM_CONTROL_SIZE);
    fill_header(&h, g_ctx.name, 1u, (uint64_t)capacity, instance);
    header_seal(&h);
    slot_write(control, 0u, &h);
    memory_barrier();
    atomic_store_u32((unsigned char *)control + CSM_ACTIVE_OFFSET, 0u);
    os_unmap_file(control, CSM_CONTROL_SIZE);
    if (instance_out != NULL) {
        *instance_out = instance;
    }
    return 1;
}

static void close_life(void)
{
    if (!OS_FILE_INVALID(g_ctx.life)) {
        os_unlock_file(g_ctx.life);
        os_close_file(&g_ctx.life);
    }
}

static void detach_at_exit(void)
{
    if (!g_ctx.attached) {
        return;
    }
    close_life();
    g_ctx.attached = 0;
    drop_mapping_caches();
    {
        os_file_t init;
        if (os_open_file(g_ctx.paths.init, 1, &init)) {
            if (os_lock_file(init, 1, 1) == ACQ_OK) {
                os_file_t life;
                if (os_open_file(g_ctx.paths.life, 1, &life)) {
                    if (os_lock_file(life, 1, 1) == ACQ_OK) {
                        remove_all_arena_data(&g_ctx.paths);
                        os_unlock_file(life);
                    }
                    os_close_file(&life);
                }
                os_unlock_file(init);
            }
            os_close_file(&init);
        }
    }
}

static csm_massdata_status_t attach_arena(void)
{
    char name[CSM_ARENA_NAME_MAX];
    os_file_t init;
    os_file_t life;
    csm_acquire_result_t ar;
    if (!os_getenv("CSM_MASSDATA_ARENA", name, sizeof(name)) || name[0] == '\0') {
        uint32_t scope = os_find_labview_pid();
        if (scope != 0u) {
            snprintf(name, sizeof(name), "labview-%lu", (unsigned long)scope);
        } else {
            snprintf(name, sizeof(name), "process-%lu",
                     (unsigned long)os_current_pid());
        }
    }
    if (!arena_name_valid(name)) {
        return CSM_MASSDATA_ERR_ARENA_NAME;
    }
    strcpy(g_ctx.name, name);
    g_ctx.default_capacity = CSM_MASSDATA_DEFAULT_CACHE_SIZE;
    if (!build_paths(name, &g_ctx.paths)) {
        return CSM_MASSDATA_ERR_IO;
    }
    if (!os_ensure_dir_tree(g_ctx.paths.dir)) {
        return CSM_MASSDATA_ERR_IO;
    }
    if (!os_open_file(g_ctx.paths.init, 1, &init)) {
        return CSM_MASSDATA_ERR_IO;
    }
    if (os_lock_file(init, 1, 0) != ACQ_OK) {
        os_close_file(&init);
        return CSM_MASSDATA_ERR_IO;
    }
    if (!os_open_file(g_ctx.paths.life, 1, &life)) {
        os_close_file(&init);
        return CSM_MASSDATA_ERR_IO;
    }
    ar = os_lock_file(life, 1, 1);
    if (ar == ACQ_OK) {
        int ok = reset_arena_files(&g_ctx.paths, g_ctx.default_capacity, NULL);
        os_unlock_file(life);
        if (!ok || os_lock_file(life, 0, 0) != ACQ_OK) {
            os_close_file(&life);
            os_close_file(&init);
            return CSM_MASSDATA_ERR_IO;
        }
    } else if (ar == ACQ_BUSY) {
        if (os_lock_file(life, 0, 0) != ACQ_OK) {
            os_close_file(&life);
            os_close_file(&init);
            return CSM_MASSDATA_ERR_IO;
        }
    } else {
        os_close_file(&life);
        os_close_file(&init);
        return CSM_MASSDATA_ERR_IO;
    }
    os_close_file(&init);
    g_ctx.life = life;
    g_ctx.attached = 1;
    os_pin_library();
    atexit(detach_at_exit);
    return CSM_MASSDATA_OK;
}

static csm_massdata_status_t ensure_attached(void)
{
    csm_massdata_status_t st;
    if (g_ctx.attached) {
        return CSM_MASSDATA_OK;
    }
    attach_guard_lock();
    if (!g_ctx.attached) {
        st = attach_arena();
        if (st != CSM_MASSDATA_OK) {
            attach_guard_unlock();
            return st;
        }
    }
    attach_guard_unlock();
    return CSM_MASSDATA_OK;
}

/* ------------------------------------------------------------------------- */
/*  Locking operations                                                      */
/* ------------------------------------------------------------------------- */

typedef struct access_guard_s {
    os_file_t file;
    int locked;
} access_guard_t;

static csm_massdata_status_t acquire_access(int exclusive, int wait, access_guard_t *g)
{
    csm_acquire_result_t r;
    g->locked = 0;
    if (!os_open_file(g_ctx.paths.access, 1, &g->file)) {
        return CSM_MASSDATA_ERR_IO;
    }
    r = os_lock_file(g->file, exclusive, wait ? 0 : 1);
    if (r == ACQ_BUSY) {
        os_close_file(&g->file);
        return CSM_MASSDATA_ERR_IO;
    }
    if (r != ACQ_OK) {
        os_close_file(&g->file);
        return CSM_MASSDATA_ERR_IO;
    }
    g->locked = 1;
    return CSM_MASSDATA_OK;
}

static void release_access(access_guard_t *g)
{
    if (g->locked) {
        os_unlock_file(g->file);
        g->locked = 0;
    }
    os_close_file(&g->file);
}

/* ------------------------------------------------------------------------- */
/*  Control and data mappings                                               */
/* ------------------------------------------------------------------------- */

typedef struct control_map_s {
    os_file_t file;
    void *view;
    int mapped;
} control_map_t;

static csm_massdata_status_t map_control(int create, control_map_t *m)
{
    os_file_t file;
    uint64_t size = 0;
    m->mapped = 0;
    cache_guard_lock();
    if (!g_ctrl_cache.valid) {
        void *view = NULL;
        if (!os_open_file(g_ctx.paths.control, create, &file)) {
            cache_guard_unlock();
            return CSM_MASSDATA_ERR_IO;
        }
        if (!os_file_size(file, &size) || size < CSM_CONTROL_SIZE) {
            if (!create) {
                os_close_file(&file);
                cache_guard_unlock();
                return CSM_MASSDATA_ERR_IO;
            }
            if (!os_set_file_size(file, CSM_CONTROL_SIZE)) {
                os_close_file(&file);
                cache_guard_unlock();
                return CSM_MASSDATA_ERR_IO;
            }
        }
        if (!os_map_file(file, CSM_CONTROL_SIZE, &view)) {
            os_close_file(&file);
            cache_guard_unlock();
            return CSM_MASSDATA_ERR_IO;
        }
        os_close_file(&file);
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
    cache_guard_unlock();
    return CSM_MASSDATA_OK;
}

static void unmap_control(control_map_t *m)
{
    if (m->mapped) {
        cache_guard_lock();
        if (g_ctrl_cache.refs > 0) {
            g_ctrl_cache.refs--;
        }
        cache_guard_unlock();
        m->mapped = 0;
    }
}

typedef struct data_map_s {
    void *view;
    int mapped;
} data_map_t;

static csm_massdata_status_t map_data(const csm_header_t *h, data_map_t *m)
{
    char path[2048];
    os_file_t file;
    uint64_t size = 0;
    void *view = NULL;
    m->mapped = 0;
    cache_guard_lock();
    if (g_data_cache.valid && g_data_cache.generation == h->data_gen &&
        g_data_cache.length == h->capacity) {
        g_data_cache.refs++;
        m->view = g_data_cache.view;
        m->mapped = 1;
        cache_guard_unlock();
        return CSM_MASSDATA_OK;
    }
    if (g_data_cache.valid && g_data_cache.refs > 0) {
        cache_guard_unlock();
        return CSM_MASSDATA_ERR_IO;
    }
    if (g_data_cache.valid) {
        os_unmap_file(g_data_cache.view, g_data_cache.length);
        g_data_cache.valid = 0;
        g_data_cache.view = NULL;
    }
    data_file_path(&g_ctx.paths, h->data_gen, path, sizeof(path));
    if (!os_open_file(path, 0, &file)) {
        cache_guard_unlock();
        return CSM_MASSDATA_ERR_IO;
    }
    if (!os_file_size(file, &size) || size != h->capacity) {
        os_close_file(&file);
        cache_guard_unlock();
        return CSM_MASSDATA_ERR_IO;
    }
    if (!os_map_file(file, h->capacity, &view)) {
        os_close_file(&file);
        cache_guard_unlock();
        return CSM_MASSDATA_ERR_IO;
    }
    os_close_file(&file);
    g_data_cache.view = view;
    g_data_cache.generation = h->data_gen;
    g_data_cache.length = h->capacity;
    g_data_cache.valid = 1;
    g_data_cache.refs = 1;
    m->view = view;
    m->mapped = 1;
    cache_guard_unlock();
    return CSM_MASSDATA_OK;
}

static void unmap_data(data_map_t *m)
{
    if (m->mapped) {
        cache_guard_lock();
        if (g_data_cache.refs > 0) {
            g_data_cache.refs--;
        }
        cache_guard_unlock();
        m->mapped = 0;
    }
}

static int data_cache_is_current(const csm_header_t *h)
{
    int current;
    cache_guard_lock();
    current = g_data_cache.valid && g_data_cache.generation == h->data_gen &&
              g_data_cache.length == h->capacity;
    cache_guard_unlock();
    return current;
}

static void evict_data_cache(void)
{
    cache_guard_lock();
    if (g_data_cache.valid && g_data_cache.refs == 0) {
        os_unmap_file(g_data_cache.view, g_data_cache.length);
        g_data_cache.view = NULL;
        g_data_cache.valid = 0;
    }
    cache_guard_unlock();
}

static void drop_mapping_caches(void)
{
    cache_guard_lock();
    if (g_data_cache.valid) {
        os_unmap_file(g_data_cache.view, g_data_cache.length);
        g_data_cache.view = NULL;
        g_data_cache.valid = 0;
        g_data_cache.refs = 0;
    }
    if (g_ctrl_cache.valid) {
        os_unmap_file(g_ctrl_cache.view, CSM_CONTROL_SIZE);
        g_ctrl_cache.view = NULL;
        g_ctrl_cache.valid = 0;
        g_ctrl_cache.refs = 0;
    }
    cache_guard_unlock();
}

static int data_file_is_valid(const csm_header_t *h)
{
    char path[2048];
    os_file_t f;
    uint64_t size = 0;
    int ok;
    data_file_path(&g_ctx.paths, h->data_gen, path, sizeof(path));
    if (!os_open_file(path, 0, &f)) {
        return 0;
    }
    ok = os_file_size(f, &size) && size == h->capacity;
    os_close_file(&f);
    return ok;
}

/* ------------------------------------------------------------------------- */
/*  Recovery                                                                */
/* ------------------------------------------------------------------------- */

static csm_massdata_status_t recover_exclusive(control_map_t *ctrl, csm_header_t *out)
{
    csm_header_t h = {0};
    uint32_t source_slot = 1u;
    int active_ok = 0;
    csm_massdata_status_t unsupported = CSM_MASSDATA_OK;
    int have = load_best_header(ctrl->view, &h, &source_slot, &active_ok, &unsupported);
    (void)source_slot;
    if (!have && unsupported != CSM_MASSDATA_OK) {
        return unsupported;
    }
    if (!have) {
        char data_path[2048];
        uint64_t instance = make_instance_id();
        uint64_t gen = splitmix64(instance) & 0x7FFFFFFFFFFFFFFFull;
        os_file_t df;
        if (gen == 0u) {
            gen = 1u;
        }
        data_file_path(&g_ctx.paths, gen, data_path, sizeof(data_path));
        if (!os_open_file(data_path, 1, &df)) {
            return CSM_MASSDATA_ERR_IO;
        }
        if (!os_set_file_size(df, g_ctx.default_capacity)) {
            os_close_file(&df);
            return CSM_MASSDATA_ERR_IO;
        }
        os_close_file(&df);
        memset(ctrl->view, 0, CSM_CONTROL_SIZE);
        fill_header(&h, g_ctx.name, gen, (uint64_t)g_ctx.default_capacity, instance);
        header_seal(&h);
        slot_write(ctrl->view, 0u, &h);
        memory_barrier();
        atomic_store_u32((unsigned char *)ctrl->view + CSM_ACTIVE_OFFSET, 0u);
        *out = h;
        return CSM_MASSDATA_OK;
    }
    if (active_ok && h.state == 0u && data_file_is_valid(&h)) {
        *out = h;
        return CSM_MASSDATA_OK;
    }
    {
        uint64_t total = h.write_total;
        uint64_t capacity = h.capacity;
        uint64_t gen = h.data_gen;
        if (h.state != 0u && h.pending_start > total) {
            total = h.pending_start;
        }
        if (capacity == 0u) {
            capacity = (uint64_t)g_ctx.default_capacity;
        }
        if (!data_file_is_valid(&h)) {
            char data_path[2048];
            os_file_t df;
            gen = h.data_gen + 1u;
            while (gen == 0u) {
                gen++;
            }
            data_file_path(&g_ctx.paths, gen, data_path, sizeof(data_path));
            if (!os_open_file(data_path, 1, &df)) {
                return CSM_MASSDATA_ERR_IO;
            }
            if (!os_set_file_size(df, capacity)) {
                os_close_file(&df);
                return CSM_MASSDATA_ERR_IO;
            }
            os_close_file(&df);
        }
        h.state = 0u;
        h.data_gen = gen;
        h.capacity = capacity;
        h.floor = total < UINT64_MAX ? total + 1u : total;
        h.write_total = h.floor;
        h.pending_start = 0u;
        h.pending_size = 0u;
        h.seq++;
        h.magic = CSM_ARENA_MAGIC;
        h.version = CSM_MASSDATA_ABI_VERSION;
        memcpy(h.name, g_ctx.name, strlen(g_ctx.name) + 1u);
        if (h.floor < h.write_total) {
            h.floor = h.write_total;
        }
        publish_header(ctrl->view, &h);
        *out = h;
        return CSM_MASSDATA_OK;
    }
}

static csm_massdata_status_t ensure_clean_exclusive(control_map_t *ctrl, csm_header_t *h)
{
    csm_massdata_status_t st;
    csm_header_t tmp;
    uint32_t slot = 0;
    st = map_control(1, ctrl);
    if (st != CSM_MASSDATA_OK) {
        return st;
    }
    if (load_active_header(ctrl->view, &tmp, &slot) && tmp.state == 0u &&
        (data_cache_is_current(&tmp) || data_file_is_valid(&tmp))) {
        *h = tmp;
        return CSM_MASSDATA_OK;
    }
    st = recover_exclusive(ctrl, h);
    if (st != CSM_MASSDATA_OK) {
        unmap_control(ctrl);
    }
    return st;
}

/* ------------------------------------------------------------------------- */
/*  Public operations                                                       */
/* ------------------------------------------------------------------------- */

static csm_massdata_status_t encode_data(const void *data,
                                         size_t data_size,
                                         const char *data_type,
                                         char *argument,
                                         size_t argument_cap)
{
    access_guard_t guard;
    control_map_t ctrl;
    data_map_t data_map;
    csm_header_t h;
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
    if (data_type != NULL) {
        size_t dt_len = strlen(data_type);
        if (dt_len + 1u > CSM_MASSDATA_MAX_DATATYPE_LEN) {
            return CSM_MASSDATA_ERR_BUFFER_TOO_SMALL;
        }
        if (strpbrk(data_type, ";<>") != NULL) {
            return CSM_MASSDATA_ERR_INVALID_ARG;
        }
    }
    st = ensure_attached();
    if (st != CSM_MASSDATA_OK) {
        return st;
    }
    local_write_lock();
    st = acquire_access(1, 1, &guard);
    if (st != CSM_MASSDATA_OK) {
        local_write_unlock();
        return st;
    }
    st = ensure_clean_exclusive(&ctrl, &h);
    if (st != CSM_MASSDATA_OK) {
        release_access(&guard);
        local_write_unlock();
        return st;
    }
    if ((uint64_t)data_size > h.capacity) {
        unmap_control(&ctrl);
        release_access(&guard);
        local_write_unlock();
        return CSM_MASSDATA_ERR_CACHE_TOO_SMALL;
    }
    st = map_data(&h, &data_map);
    if (st != CSM_MASSDATA_OK) {
        unmap_control(&ctrl);
        release_access(&guard);
        local_write_unlock();
        return st;
    }
    start = h.write_total;
    if (data_size > 0u && start > UINT64_MAX - (uint64_t)data_size) {
        unmap_data(&data_map);
        unmap_control(&ctrl);
        release_access(&guard);
        local_write_unlock();
        return CSM_MASSDATA_ERR_NO_MEMORY;
    }
    pending = h;
    pending.state = 1u;
    pending.seq++;
    pending.pending_start = start;
    pending.pending_size = (uint64_t)data_size;
    publish_header(ctrl.view, &pending);
    memory_barrier();
    if (data_size > 0u) {
        offset = (size_t)(start % h.capacity);
        first_run = (size_t)h.capacity - offset;
        if (data_size <= first_run) {
            memcpy((unsigned char *)data_map.view + offset, data, data_size);
        } else {
            memcpy((unsigned char *)data_map.view + offset, data, first_run);
            memcpy(data_map.view, (const unsigned char *)data + first_run, data_size - first_run);
        }
    }
    memory_barrier();
    new_total = start + (uint64_t)data_size;
    new_floor = new_total > h.capacity ? new_total - h.capacity : 0u;
    if (new_floor < h.floor) {
        new_floor = h.floor;
    }
    committed = h;
    committed.state = 0u;
    committed.seq++;
    committed.write_total = new_total;
    committed.floor = new_floor;
    committed.pending_start = 0u;
    committed.pending_size = 0u;
    committed.last_write_start = start;
    committed.last_write_size = (uint64_t)data_size;
    publish_header(ctrl.view, &committed);
    if (data_type != NULL) {
        written = snprintf(local_arg, sizeof(local_arg),
                           CSM_PREFIX "Start:%" PRIu64 ";Size:%" PRIu64 ";DataType:%s",
                           start, (uint64_t)data_size, data_type);
    } else {
        written = snprintf(local_arg, sizeof(local_arg),
                           CSM_PREFIX "Start:%" PRIu64 ";Size:%" PRIu64,
                           start, (uint64_t)data_size);
    }
    unmap_data(&data_map);
    unmap_control(&ctrl);
    release_access(&guard);
    local_write_unlock();
    if (written < 0 || (size_t)written >= sizeof(local_arg) ||
        (size_t)written >= argument_cap) {
        return CSM_MASSDATA_ERR_BUFFER_TOO_SMALL;
    }
    memcpy(argument, local_arg, (size_t)written + 1u);
    return CSM_MASSDATA_OK;
}

csm_massdata_status_t CSM_ConfigMassDataParameterCacheSize(size_t size)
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

    if (size == 0u || (uint64_t)size > CSM_MAX_CAPACITY_32) {
        return CSM_MASSDATA_ERR_INVALID_ARG;
    }
    st = ensure_attached();
    if (st != CSM_MASSDATA_OK) {
        return st;
    }
    local_write_lock();
    st = acquire_access(1, 1, &guard);
    if (st != CSM_MASSDATA_OK) {
        local_write_unlock();
        return st;
    }
    st = ensure_clean_exclusive(&ctrl, &h);
    if (st != CSM_MASSDATA_OK) {
        release_access(&guard);
        local_write_unlock();
        return st;
    }
    if (h.write_total == UINT64_MAX) {
        unmap_control(&ctrl);
        release_access(&guard);
        local_write_unlock();
        return CSM_MASSDATA_ERR_NO_MEMORY;
    }
    gen = h.data_gen + 1u;
    if (gen == 0u) {
        gen = 1u;
    }
    data_file_path(&g_ctx.paths, gen, data_path, sizeof(data_path));
    if (!os_open_file(data_path, 1, &df)) {
        unmap_control(&ctrl);
        release_access(&guard);
        local_write_unlock();
        return CSM_MASSDATA_ERR_IO;
    }
    if (!os_set_file_size(df, (uint64_t)size)) {
        os_close_file(&df);
        unmap_control(&ctrl);
        release_access(&guard);
        local_write_unlock();
        return CSM_MASSDATA_ERR_NO_MEMORY;
    }
    os_close_file(&df);
    old_gen = h.data_gen;
    floor = h.write_total + 1u;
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
    publish_header(ctrl.view, &next);
    evict_data_cache();
    if (old_gen != gen) {
        char old_path[2048];
        data_file_path(&g_ctx.paths, old_gen, old_path, sizeof(old_path));
        os_delete_file(old_path);
    }
    unmap_control(&ctrl);
    release_access(&guard);
    local_write_unlock();
    return CSM_MASSDATA_OK;
}

csm_massdata_status_t CSM_ConvertMassDataToArgument(const void *data,
                                                    size_t data_size,
                                                    char *argument,
                                                    size_t argument_cap)
{
    return encode_data(data, data_size, NULL, argument, argument_cap);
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
    return encode_data(data, data_size, data_type, argument, argument_cap);
}

static csm_massdata_status_t record_read(uint64_t generation, uint64_t start, uint64_t size)
{
    access_guard_t guard;
    control_map_t ctrl;
    csm_header_t h;
    csm_massdata_status_t st;
    local_write_lock();
    st = acquire_access(1, 1, &guard);
    if (st != CSM_MASSDATA_OK) {
        local_write_unlock();
        return st;
    }
    st = ensure_clean_exclusive(&ctrl, &h);
    if (st == CSM_MASSDATA_OK && h.data_gen == generation) {
        h.last_read_start = start;
        h.last_read_size = size;
        h.seq++;
        publish_header(ctrl.view, &h);
    }
    if (st == CSM_MASSDATA_OK) {
        unmap_control(&ctrl);
    }
    release_access(&guard);
    local_write_unlock();
    return st;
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
    data_map_t data_map;
    csm_header_t h;
    uint64_t generation = 0;
    int recovered_exclusive = 0;

    if (data_size_out == NULL) {
        return CSM_MASSDATA_ERR_INVALID_ARG;
    }
    st = parse_argument(argument, &start, &size, NULL, 0u);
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
    st = ensure_attached();
    if (st != CSM_MASSDATA_OK) {
        return st;
    }
    for (;;) {
        int exclusive = recovered_exclusive;
        if (!exclusive) {
            local_read_lock();
            st = acquire_access(0, 1, &guard);
            if (st != CSM_MASSDATA_OK) {
                local_read_unlock();
                return st;
            }
            st = map_control(0, &ctrl);
            if (st == CSM_MASSDATA_OK &&
                (!load_active_header(ctrl.view, &h, NULL) || h.state != 0u)) {
                unmap_control(&ctrl);
                st = CSM_MASSDATA_ERR_OVERWRITTEN;
            }
            if (st != CSM_MASSDATA_OK || map_data(&h, &data_map) != CSM_MASSDATA_OK) {
                if (st == CSM_MASSDATA_OK) {
                    unmap_control(&ctrl);
                }
                release_access(&guard);
                local_read_unlock();
                recovered_exclusive = 1;
                continue;
            }
        } else {
            local_write_lock();
            st = acquire_access(1, 1, &guard);
            if (st != CSM_MASSDATA_OK) {
                local_write_unlock();
                return st;
            }
            st = ensure_clean_exclusive(&ctrl, &h);
            if (st != CSM_MASSDATA_OK) {
                release_access(&guard);
                local_write_unlock();
                return st;
            }
            if (map_data(&h, &data_map) != CSM_MASSDATA_OK) {
                unmap_control(&ctrl);
                release_access(&guard);
                local_write_unlock();
                return CSM_MASSDATA_ERR_IO;
            }
        }
        if (size > h.capacity || start < h.floor || start > h.write_total ||
            (size > 0u && start > UINT64_MAX - size) ||
            start + size > h.write_total) {
            unmap_data(&data_map);
            unmap_control(&ctrl);
            release_access(&guard);
            if (exclusive) {
                local_write_unlock();
            } else {
                local_read_unlock();
            }
            return CSM_MASSDATA_ERR_OVERWRITTEN;
        }
        if (size > 0u) {
            size_t offset = (size_t)(start % h.capacity);
            size_t first_run = (size_t)h.capacity - offset;
            if ((size_t)size <= first_run) {
                memcpy(data, (const unsigned char *)data_map.view + offset, (size_t)size);
            } else {
                memcpy(data, (const unsigned char *)data_map.view + offset, first_run);
                memcpy((unsigned char *)data + first_run,
                       data_map.view, (size_t)size - first_run);
            }
        }
        generation = h.data_gen;
        unmap_data(&data_map);
        unmap_control(&ctrl);
        release_access(&guard);
        if (exclusive) {
            local_write_unlock();
        } else {
            local_read_unlock();
        }
        break;
    }
    (void)record_read(generation, start, size);
    return CSM_MASSDATA_OK;
}

csm_massdata_status_t CSM_MassDataResolveArgument(const char *argument, size_t *data_size_out)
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
    st = parse_argument(argument, &start, &size, NULL, 0u);
    if (st != CSM_MASSDATA_OK) {
        return st;
    }
    if (size > (uint64_t)SIZE_MAX) {
        return CSM_MASSDATA_ERR_PARSE;
    }
    st = ensure_attached();
    if (st != CSM_MASSDATA_OK) {
        return st;
    }
    for (attempt = 0; attempt < 2; attempt++) {
        int exclusive = attempt != 0;
        if (exclusive) {
            local_write_lock();
        } else {
            local_read_lock();
        }
        st = acquire_access(exclusive ? 1 : 0, 1, &guard);
        if (st != CSM_MASSDATA_OK) {
            if (exclusive) {
                local_write_unlock();
            } else {
                local_read_unlock();
            }
            return st;
        }
        if (exclusive) {
            st = ensure_clean_exclusive(&ctrl, &h);
            if (st != CSM_MASSDATA_OK) {
                release_access(&guard);
                local_write_unlock();
                return st;
            }
        } else {
            st = map_control(0, &ctrl);
            if (st != CSM_MASSDATA_OK) {
                release_access(&guard);
                local_read_unlock();
                continue;
            }
            if (!load_active_header(ctrl.view, &h, NULL) || h.state != 0u) {
                unmap_control(&ctrl);
                release_access(&guard);
                local_read_unlock();
                continue;
            }
        }
        if (size > h.capacity || start < h.floor || start > h.write_total ||
            (size > 0u && start > UINT64_MAX - size) || start + size > h.write_total) {
            unmap_control(&ctrl);
            release_access(&guard);
            if (exclusive) {
                local_write_unlock();
            } else {
                local_read_unlock();
            }
            return CSM_MASSDATA_ERR_OVERWRITTEN;
        }
        *data_size_out = (size_t)size;
        unmap_control(&ctrl);
        release_access(&guard);
        if (exclusive) {
            local_write_unlock();
        } else {
            local_read_unlock();
        }
        return CSM_MASSDATA_OK;
    }
    return CSM_MASSDATA_ERR_OVERWRITTEN;
}

csm_massdata_status_t CSM_MassDataDataTypeString(const char *argument,
                                                 char *argument_dup,
                                                 size_t argument_dup_cap,
                                                 char *data_type,
                                                 size_t data_type_cap)
{
    csm_massdata_status_t st;
    uint64_t start;
    uint64_t size;
    if (argument == NULL || data_type == NULL || data_type_cap == 0u) {
        return CSM_MASSDATA_ERR_INVALID_ARG;
    }
    st = parse_argument(argument, &start, &size, data_type, data_type_cap);
    if (st != CSM_MASSDATA_OK) {
        return st;
    }
    if (argument_dup != NULL) {
        size_t len = strlen(argument);
        if (len + 1u > argument_dup_cap) {
            return CSM_MASSDATA_ERR_BUFFER_TOO_SMALL;
        }
        memcpy(argument_dup, argument, len + 1u);
    }
    return CSM_MASSDATA_OK;
}

csm_massdata_status_t CSM_MassDataParameterStatus(csm_massdata_operation_t *active_read,
                                                  csm_massdata_operation_t *active_write,
                                                  size_t *cache_size)
{
    access_guard_t guard;
    control_map_t ctrl;
    csm_header_t h;
    csm_massdata_status_t st;
    st = ensure_attached();
    if (st != CSM_MASSDATA_OK) {
        return st;
    }
    local_read_lock();
    st = acquire_access(0, 1, &guard);
    if (st != CSM_MASSDATA_OK) {
        local_read_unlock();
        return st;
    }
    if (map_control(0, &ctrl) != CSM_MASSDATA_OK ||
        !load_active_header(ctrl.view, &h, NULL) || h.state != 0u) {
        if (ctrl.mapped) {
            unmap_control(&ctrl);
        }
        release_access(&guard);
        local_read_unlock();
        local_write_lock();
        st = acquire_access(1, 1, &guard);
        if (st == CSM_MASSDATA_OK) {
            st = ensure_clean_exclusive(&ctrl, &h);
            if (st == CSM_MASSDATA_OK) {
                if (active_read != NULL) {
                    active_read->start = h.last_read_start;
                    active_read->size = h.last_read_size;
                }
                if (active_write != NULL) {
                    active_write->start = h.last_write_start;
                    active_write->size = h.last_write_size;
                }
                if (cache_size != NULL) {
                    *cache_size = (size_t)h.capacity;
                }
                unmap_control(&ctrl);
            }
            release_access(&guard);
        }
        local_write_unlock();
        return st;
    }
    if (active_read != NULL) {
        active_read->start = h.last_read_start;
        active_read->size = h.last_read_size;
    }
    if (active_write != NULL) {
        active_write->start = h.last_write_start;
        active_write->size = h.last_write_size;
    }
    if (cache_size != NULL) {
        *cache_size = (size_t)h.capacity;
    }
    unmap_control(&ctrl);
    release_access(&guard);
    local_read_unlock();
    return CSM_MASSDATA_OK;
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
    csm_massdata_status_t st = ensure_attached();
    if (st != CSM_MASSDATA_OK) {
        return st;
    }
    local_read_lock();
    st = acquire_access(0, 1, &guard);
    if (st != CSM_MASSDATA_OK) {
        local_read_unlock();
        return st;
    }
    st = map_control(0, &ctrl);
    if (st == CSM_MASSDATA_OK && load_active_header(ctrl.view, &h, NULL) && h.state == 0u) {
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
        unmap_control(&ctrl);
        release_access(&guard);
        local_read_unlock();
        return CSM_MASSDATA_OK;
    }
    if (st == CSM_MASSDATA_OK) {
        unmap_control(&ctrl);
    }
    release_access(&guard);
    local_read_unlock();
    local_write_lock();
    st = acquire_access(1, 1, &guard);
    if (st == CSM_MASSDATA_OK) {
        st = ensure_clean_exclusive(&ctrl, &h);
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
            unmap_control(&ctrl);
        }
        release_access(&guard);
    }
    local_write_unlock();
    return st;
}

uint32_t CSM_MassDataGetAbiVersion(void)
{
    return CSM_MASSDATA_ABI_VERSION;
}
