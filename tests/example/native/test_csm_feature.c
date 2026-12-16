#if !defined(_WIN32) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "csm_feature.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <process.h>
#define CSM_FEATURE_GETPID _getpid
#else
#include <unistd.h>
#define CSM_FEATURE_GETPID getpid
#endif

#define TEST_SAMPLE_COUNT 512
#define TEST_SAMPLE_RATE 1000.0
#define TEST_FREQUENCY 37.5
#define TEST_AMPLITUDE 2.25
#define TEST_OFFSET -0.75
#define TEST_PHASE 0.4
#define TEST_TOLERANCE 1e-6

static int fail(const char *message)
{
    fprintf(stderr, "test_csm_feature: %s\n", message);
    return 1;
}

static double normalized_phase_difference(double left, double right)
{
    double diff = fmod(left - right + 3.14159265358979323846,
                       6.283185307179586476925286766559);
    if (diff < 0.0) {
        diff += 6.283185307179586476925286766559;
    }
    return fabs(diff - 3.14159265358979323846);
}

int main(void)
{
    char arena[64];
    char argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
    double amplitude = 0.0;
    double frequency = 0.0;
    double phase = 0.0;
    double offset = 0.0;
    double residual = 0.0;
    int32_t status;

    snprintf(arena, sizeof(arena), "csm-feature-test-%ld",
             (long)CSM_FEATURE_GETPID());
#if defined(_WIN32)
    _putenv_s("CSM_MASSDATA_ARENA", arena);
#else
    setenv("CSM_MASSDATA_ARENA", arena, 1);
#endif

    status = CSM_ConfigMassDataParameterCacheSize(8192, 0);
    if (status != CSM_MASSDATA_OK) {
        return fail("config cache failed");
    }

    status = csm_feature_generate_sine(TEST_SAMPLE_COUNT, TEST_SAMPLE_RATE,
                                       TEST_FREQUENCY, TEST_AMPLITUDE,
                                       TEST_OFFSET, TEST_PHASE, argument,
                                       (int32_t)sizeof(argument));
    if (status != CSM_MASSDATA_OK) {
        return fail("generate sine failed");
    }
    if (strstr(argument, ";DataType:1D DBL") == NULL) {
        return fail("generate sine missing DataType");
    }

    status = csm_feature_verify_sine(argument, TEST_SAMPLE_RATE, &amplitude,
                                     &frequency, &phase, &offset, &residual);
    if (status != CSM_MASSDATA_OK) {
        return fail("verify sine failed");
    }
    if (fabs(amplitude - TEST_AMPLITUDE) > TEST_TOLERANCE ||
        fabs(frequency - TEST_FREQUENCY) > TEST_TOLERANCE ||
        fabs(offset - TEST_OFFSET) > TEST_TOLERANCE ||
        normalized_phase_difference(phase, TEST_PHASE) > TEST_TOLERANCE ||
        residual > TEST_TOLERANCE) {
        return fail("verify sine parameter mismatch");
    }

    {
        unsigned char raw[4 + TEST_SAMPLE_COUNT * 8];
        double omega = 6.283185307179586476925286766559 * TEST_FREQUENCY /
                       TEST_SAMPLE_RATE;
        char plain_argument[CSM_MASSDATA_MAX_ARGUMENT_LEN];
        size_t i;
        raw[0] = 0;
        raw[1] = 0;
        raw[2] = 2;
        raw[3] = 0;
        for (i = 0; i < TEST_SAMPLE_COUNT; ++i) {
            double value = TEST_OFFSET +
                           TEST_AMPLITUDE * sin(omega * (double)i + TEST_PHASE);
            uint64_t bits;
            size_t byte_index;
            memcpy(&bits, &value, sizeof(bits));
            for (byte_index = 0; byte_index < sizeof(bits); ++byte_index) {
                raw[4 + i * sizeof(bits) + byte_index] =
                    (unsigned char)(bits >> (8u * (sizeof(bits) - byte_index - 1u)));
            }
        }
        status = (int32_t)CSM_ConvertMassDataToArgument(
            raw, sizeof(raw), plain_argument, sizeof(plain_argument));
        if (status != CSM_MASSDATA_OK) {
            return fail("core write flattened DBL failed");
        }
        amplitude = frequency = phase = offset = residual = 0.0;
        status = csm_feature_verify_sine(plain_argument, TEST_SAMPLE_RATE,
                                         &amplitude, &frequency, &phase,
                                         &offset, &residual);
        if (status != CSM_MASSDATA_OK ||
            fabs(amplitude - TEST_AMPLITUDE) > TEST_TOLERANCE ||
            fabs(frequency - TEST_FREQUENCY) > TEST_TOLERANCE ||
            fabs(offset - TEST_OFFSET) > TEST_TOLERANCE ||
            normalized_phase_difference(phase, TEST_PHASE) > TEST_TOLERANCE ||
            residual > TEST_TOLERANCE) {
            return fail("verify sine rejected flattened DBL");
        }

        raw[3] = 1;
        status = (int32_t)CSM_ConvertMassDataToArgument(
            raw, sizeof(raw), plain_argument, sizeof(plain_argument));
        if (status != CSM_MASSDATA_OK ||
            csm_feature_verify_sine(plain_argument, TEST_SAMPLE_RATE, NULL,
                                    NULL, NULL, NULL, NULL) != CSM_MASSDATA_ERR_PARSE) {
            return fail("verify sine accepted inconsistent array length");
        }
        raw[3] = 0;
        status = (int32_t)CSM_ConvertMassDataToArgumentWithDataType(
            raw, sizeof(raw), "1D U8", plain_argument, sizeof(plain_argument));
        if (status != CSM_MASSDATA_OK) {
            return fail("core write wrong type failed");
        }
        if (csm_feature_verify_sine(plain_argument, TEST_SAMPLE_RATE, NULL,
                                    NULL, NULL, NULL, NULL) !=
            CSM_MASSDATA_ERR_PARSE) {
            return fail("verify sine accepted wrong DataType");
        }
    }

    printf("test_csm_feature passed\n");
    return 0;
}
