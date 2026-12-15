#include "posix_feature.h"
#include "csm_massdata.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#define sleep_ms(ms) Sleep((DWORD)(ms))
#else
#include <unistd.h>
#define sleep_ms(ms) usleep((useconds_t)(ms) * 1000u)
#endif

static int file_exists(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f != NULL) {
        fclose(f);
        return 1;
    }
    return 0;
}

static int wait_file(const char *path, int timeout_ms)
{
    int waited = 0;
    while (!file_exists(path)) {
        if (waited >= timeout_ms) {
            return 0;
        }
        sleep_ms(10);
        waited += 10;
    }
    return 1;
}

static int write_file(const char *path, const char *text)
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
    if (fwrite(text, 1, strlen(text), f) != strlen(text)) {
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

static int read_arg_file(const char *path, char *out, size_t cap)
{
    FILE *f = fopen(path, "rb");
    size_t n;
    if (f == NULL) {
        return 0;
    }
    n = fread(out, 1, cap - 1u, f);
    fclose(f);
    out[n] = '\0';
    return n > 0u;
}

static void fill_pattern(unsigned char *data, size_t size, unsigned seed)
{
    size_t i;
    for (i = 0; i < size; i++) {
        data[i] = (unsigned char)((i * 37u + seed) & 0xFFu);
    }
}

int main(int argc, char **argv)
{
    const char *role;
    const char *dir;
    char path[1024];
    char arg_path[1024];
    char ack_path[1024];
    char argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    unsigned char data[4096];
    unsigned char out[4096];
    size_t size;
    size_t out_size = 0;
    unsigned seed;

    if (argc != 4) {
        fprintf(stderr, "usage: %s <a|b> <dir> <size>\n", argv[0]);
        return 2;
    }
    role = argv[1];
    dir = argv[2];
    size = (size_t)strtoul(argv[3], NULL, 10);
    if (size == 0u || size > sizeof(data)) {
        return 2;
    }
    seed = role[0] == 'a' ? 11u : 197u;
    fill_pattern(data, size, seed);
    if (CSM_ConvertMassDataToArgument(data, size, argument, sizeof(argument)) !=
        CSM_MASSDATA_OK) {
        fprintf(stderr, "%s: write failed\n", role);
        return 4;
    }
    snprintf(path, sizeof(path), "%s/%s.arg", dir, role);
    if (!write_file(path, argument)) {
        fprintf(stderr, "%s: cannot write argument file\n", role);
        return 5;
    }
    if (role[0] == 'a') {
        snprintf(arg_path, sizeof(arg_path), "%s/b.arg", dir);
        snprintf(ack_path, sizeof(ack_path), "%s/b.ack", dir);
        if (!wait_file(arg_path, 15000)) {
            fprintf(stderr, "a: timed out waiting for b\n");
            return 6;
        }
        if (!read_arg_file(arg_path, argument, sizeof(argument)) ||
            CSM_ConvertArgumentToMassData(argument, out, sizeof(out), &out_size) !=
                CSM_MASSDATA_OK) {
            fprintf(stderr, "a: cannot read b data\n");
            return 7;
        }
        fill_pattern(data, size, 197u);
        if (out_size != size || memcmp(out, data, size) != 0) {
            fprintf(stderr, "a: b data mismatch\n");
            return 8;
        }
        if (!write_file(ack_path, "ok")) {
            return 9;
        }
    } else {
        snprintf(arg_path, sizeof(arg_path), "%s/a.arg", dir);
        snprintf(ack_path, sizeof(ack_path), "%s/a.ack", dir);
        if (!wait_file(arg_path, 15000)) {
            fprintf(stderr, "b: timed out waiting for a\n");
            return 6;
        }
        if (!read_arg_file(arg_path, argument, sizeof(argument)) ||
            CSM_ConvertArgumentToMassData(argument, out, sizeof(out), &out_size) !=
                CSM_MASSDATA_OK) {
            fprintf(stderr, "b: cannot read a data\n");
            return 7;
        }
        fill_pattern(data, size, 11u);
        if (out_size != size || memcmp(out, data, size) != 0) {
            fprintf(stderr, "b: a data mismatch\n");
            return 8;
        }
        {
            char wait_ack[1024];
            snprintf(wait_ack, sizeof(wait_ack), "%s/b.ack", dir);
            if (!wait_file(wait_ack, 15000)) {
                fprintf(stderr, "b: timed out waiting for ack\n");
                return 9;
            }
        }
    }
    printf("%s completed\n", role);
    return 0;
}
