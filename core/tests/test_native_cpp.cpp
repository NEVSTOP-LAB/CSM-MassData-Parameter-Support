#include "posix_feature.h"
#include "csm_feature.h"

#include <stdlib.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#if defined(_WIN32)
#include <process.h>
#define get_process_id _getpid
#else
#include <unistd.h>
#define get_process_id getpid
#endif

namespace {

int fail(const char *message)
{
    std::fprintf(stderr, "native C++ test: %s\n", message);
    return 1;
}

} // namespace

int main()
{
    char arena[64];
    std::snprintf(arena, sizeof(arena), "native-cpp-test-%ld",
                  static_cast<long>(get_process_id()));
#if defined(_WIN32)
    _putenv_s("CSM_MASSDATA_ARENA", arena);
#else
    setenv("CSM_MASSDATA_ARENA", arena, 1);
#endif

    if (CSM_ConfigMassDataParameterCacheSize(4096, 0) != CSM_MASSDATA_OK) {
        return fail("config failed");
    }

    std::vector<std::uint8_t> payload(300);
    for (std::size_t i = 0; i < payload.size(); ++i) {
        payload[i] = static_cast<std::uint8_t>((i * 13u + 7u) & 0xFFu);
    }

    char argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    int32_t status = csm_feature_write(
        payload.data(),
        static_cast<int32_t>(payload.size()),
        argument,
        static_cast<int32_t>(sizeof(argument)));
    if (status != CSM_MASSDATA_OK) {
        return fail("feature write failed");
    }

    std::vector<std::uint8_t> restored(payload.size());
    std::size_t restored_size = 0;
    if (CSM_ConvertArgumentToMassData(argument, restored.data(), restored.size(),
                                      &restored_size) != CSM_MASSDATA_OK ||
        restored_size != payload.size() || restored != payload) {
        return fail("feature write -> core read failed");
    }

    std::vector<std::uint8_t> second(257);
    for (std::size_t i = 0; i < second.size(); ++i) {
        second[i] = static_cast<std::uint8_t>((i * 29u + 3u) & 0xFFu);
    }
    char second_argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    if (CSM_ConvertMassDataToArgumentWithDataType(
            second.data(), second.size(), "1D U8", second_argument,
            sizeof(second_argument)) != CSM_MASSDATA_OK) {
        return fail("core write failed");
    }

    int32_t required = 0;
    if (csm_feature_size(second_argument, &required) != CSM_MASSDATA_OK ||
        required != static_cast<int32_t>(second.size())) {
        return fail("feature size failed");
    }
    std::vector<std::uint8_t> read_back(static_cast<std::size_t>(required));
    int32_t read_size = 0;
    if (csm_feature_read(second_argument, read_back.data(), required, &read_size) !=
            CSM_MASSDATA_OK ||
        read_size != required || read_back != second) {
        return fail("core write -> feature read failed");
    }

    if (CSM_ConfigMassDataParameterCacheSize(64, 0) != CSM_MASSDATA_OK) {
        return fail("small config failed");
    }
    std::uint8_t small[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    char old_argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    if (csm_feature_write(small, sizeof(small), old_argument, sizeof(old_argument)) !=
        CSM_MASSDATA_OK) {
        return fail("small feature write failed");
    }
    std::vector<std::uint8_t> filler(64, 0x5A);
    char filler_argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    if (CSM_ConvertMassDataToArgument(filler.data(), filler.size(), filler_argument,
                                      sizeof(filler_argument)) != CSM_MASSDATA_OK) {
        return fail("filler write failed");
    }
    int32_t old_size = 0;
    std::vector<std::uint8_t> overwritten(sizeof(small));
    int32_t overwritten_size = 0;
    if (csm_feature_size(old_argument, &old_size) != CSM_MASSDATA_OK ||
        old_size != static_cast<int32_t>(sizeof(small)) ||
        csm_feature_read(old_argument, overwritten.data(), old_size, &overwritten_size) != CSM_MASSDATA_OK ||
        overwritten_size != old_size || overwritten != std::vector<std::uint8_t>(sizeof(small), 0x5A)) {
        return fail("overwritten argument did not read current data");
    }

    std::printf("native C++ feature and core tests passed\n");
    return 0;
}
