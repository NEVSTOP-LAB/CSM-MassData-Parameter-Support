#include "posix_feature.h"
#include "csm_feature.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#if defined(_WIN32)
#include <process.h>
#define CSM_FEATURE_GETPID _getpid
#else
#include <unistd.h>
#define CSM_FEATURE_GETPID getpid
#endif

namespace {

int fail(const char *message)
{
    std::fprintf(stderr, "native C++ test: %s\n", message);
    return 1;
}

double normalized_phase_difference(double left, double right)
{
    const double pi = 3.14159265358979323846;
    double diff = std::fmod(left - right + pi, 2.0 * pi);
    if (diff < 0.0) {
        diff += 2.0 * pi;
    }
    return std::fabs(diff - pi);
}

} // namespace

int main()
{
    constexpr int32_t sampleCount = 256;
    constexpr double sampleRate = 1000.0;
    constexpr double frequency = 50.0;
    constexpr double amplitude = 1.5;
    constexpr double offset = 0.25;
    constexpr double phase = -0.6;
    constexpr double tolerance = 1e-6;

    char arena[64];
    std::snprintf(arena, sizeof(arena), "native-cpp-test-%ld",
                  static_cast<long>(CSM_FEATURE_GETPID()));
#if defined(_WIN32)
    _putenv_s("CSM_MASSDATA_ARENA", arena);
#else
    setenv("CSM_MASSDATA_ARENA", arena, 1);
#endif

    if (CSM_ConfigMassDataParameterCacheSize(8192, 0) != CSM_MASSDATA_OK) {
        return fail("config failed");
    }

    char argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    int32_t status = csm_feature_generate_sine(
        sampleCount, sampleRate, frequency, amplitude, offset, phase, argument,
        static_cast<int32_t>(sizeof(argument)));
    if (status != CSM_MASSDATA_OK) {
        return fail("generate sine failed");
    }

    size_t size = 0;
    if (CSM_MassDataResolveArgument(argument, &size, nullptr) != CSM_MASSDATA_OK ||
        size != 4u + static_cast<size_t>(sampleCount) * sizeof(double)) {
        return fail("resolved size mismatch");
    }
    std::vector<uint8_t> restored(size);
    size_t copied = 0;
    if (CSM_ConvertArgumentToMassData(argument, restored.data(), size, &copied) !=
            CSM_MASSDATA_OK ||
        copied != size) {
        return fail("read generated waveform failed");
    }
    if (restored[0] != 0 || restored[1] != 0 || restored[2] != 1 || restored[3] != 0) {
        return fail("flattened array header mismatch");
    }

    const double omega = 6.283185307179586476925286766559 * frequency / sampleRate;
    for (int32_t i = 0; i < sampleCount; ++i) {
        double expected = offset + amplitude * std::sin(omega * static_cast<double>(i) + phase);
        uint64_t bits = 0;
        for (size_t byteIndex = 0; byteIndex < sizeof(bits); ++byteIndex) {
            bits = (bits << 8) | restored[4u + static_cast<size_t>(i) * 8u + byteIndex];
        }
        double value;
        std::memcpy(&value, &bits, sizeof(value));
        if (std::fabs(value - expected) > 1e-12) {
            return fail("generated sample mismatch");
        }
    }

    double gotAmplitude = 0.0;
    double gotFrequency = 0.0;
    double gotPhase = 0.0;
    double gotOffset = 0.0;
    double residual = 0.0;
    status = csm_feature_verify_sine(argument, sampleRate, &gotAmplitude,
                                     &gotFrequency, &gotPhase, &gotOffset,
                                     &residual);
    if (status != CSM_MASSDATA_OK ||
        std::fabs(gotAmplitude - amplitude) > tolerance ||
        std::fabs(gotFrequency - frequency) > tolerance ||
        std::fabs(gotOffset - offset) > tolerance ||
        normalized_phase_difference(gotPhase, phase) > tolerance ||
        residual > tolerance) {
        return fail("verify sine mismatch");
    }

    {
        std::vector<uint8_t> manual(size);
        manual[2] = 1;
        for (int32_t i = 0; i < sampleCount; ++i) {
            double value = offset + amplitude * std::sin(omega * static_cast<double>(i) + phase);
            uint64_t bits;
            std::memcpy(&bits, &value, sizeof(bits));
            for (size_t byteIndex = 0; byteIndex < sizeof(bits); ++byteIndex) {
                manual[4u + static_cast<size_t>(i) * 8u + byteIndex] =
                    static_cast<uint8_t>(bits >> (8u * (sizeof(bits) - byteIndex - 1u)));
            }
        }
        char manualArgument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
        status = static_cast<int32_t>(CSM_ConvertMassDataToArgumentWithDataType(
            manual.data(), manual.size(), "1D DBL", manualArgument,
            sizeof(manualArgument)));
        if (status != CSM_MASSDATA_OK) {
            return fail("manual write failed");
        }
        std::memset(&gotAmplitude, 0, sizeof(gotAmplitude));
        gotFrequency = gotPhase = gotOffset = residual = 0.0;
        status = csm_feature_verify_sine(manualArgument, sampleRate, &gotAmplitude,
                                         &gotFrequency, &gotPhase, &gotOffset,
                                         &residual);
        if (status != CSM_MASSDATA_OK ||
            std::fabs(gotAmplitude - amplitude) > tolerance ||
            std::fabs(gotFrequency - frequency) > tolerance ||
            std::fabs(gotOffset - offset) > tolerance ||
            normalized_phase_difference(gotPhase, phase) > tolerance ||
            residual > tolerance) {
            return fail("verify manual waveform mismatch");
        }
    }

    std::printf("native C++ feature and core tests passed\n");
    return 0;
}
