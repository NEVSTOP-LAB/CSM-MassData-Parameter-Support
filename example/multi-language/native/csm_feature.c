#include "csm_feature.h"

#include <float.h>
#include <limits.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define CSM_FEATURE_PI 3.14159265358979323846
#define CSM_FEATURE_TWO_PI 6.283185307179586476925286766559
#define CSM_FEATURE_DOUBLE_SIZE sizeof(double)
#define CSM_FEATURE_ARRAY_HEADER_SIZE 4u

_Static_assert(sizeof(double) == 8, "DBL requires an 8-byte double");

static void csm_feature_write_big_endian(unsigned char *buffer, uint64_t value, size_t size)
{
    size_t index;
    for (index = 0; index < size; ++index) {
        buffer[size - index - 1u] = (unsigned char)(value & 0xffu);
        value >>= 8;
    }
}

static uint64_t csm_feature_read_big_endian(const unsigned char *buffer, size_t size)
{
    uint64_t value = 0;
    size_t index;
    for (index = 0; index < size; ++index) {
        value = (value << 8) | buffer[index];
    }
    return value;
}

static int csm_feature_is_finite(double value)
{
    return value == value && value <= DBL_MAX && value >= -DBL_MAX;
}

static int32_t csm_feature_validate_sine_parameters(int32_t sample_count,
                                                    double sample_rate,
                                                    double frequency,
                                                    double amplitude,
                                                    double offset,
                                                    double phase)
{
    if (sample_count < CSM_FEATURE_SINE_MIN_SAMPLES) {
        return CSM_MASSDATA_ERR_INVALID_ARG;
    }
    if ((uint64_t)sample_count >
        ((uint64_t)SIZE_MAX - CSM_FEATURE_ARRAY_HEADER_SIZE) /
            (uint64_t)CSM_FEATURE_DOUBLE_SIZE) {
        return CSM_MASSDATA_ERR_INVALID_ARG;
    }
    if (!csm_feature_is_finite(sample_rate) || sample_rate <= 0.0) {
        return CSM_MASSDATA_ERR_INVALID_ARG;
    }
    if (!csm_feature_is_finite(frequency) || frequency <= 0.0 ||
        frequency >= sample_rate * 0.5) {
        return CSM_MASSDATA_ERR_INVALID_ARG;
    }
    if (!csm_feature_is_finite(amplitude) || amplitude < 0.0 ||
        !csm_feature_is_finite(offset) || !csm_feature_is_finite(phase)) {
        return CSM_MASSDATA_ERR_INVALID_ARG;
    }
    return CSM_MASSDATA_OK;
}

/* 给定角频率 omega（rad/sample），用线性最小二乘拟合
 * y[i] = offset + cos_coeff*cos(omega*i) + sin_coeff*sin(omega*i)，
 * 返回残差平方和。对应正弦参数满足：
 *   amplitude = hypot(cos_coeff, sin_coeff)
 *   phase = atan2(cos_coeff, sin_coeff)
 */
static int csm_feature_solve_sine_fit(const double *data,
                                      size_t count,
                                      double omega,
                                      double *offset_out,
                                      double *cos_coeff_out,
                                      double *sin_coeff_out,
                                      double *sse_out)
{
    double sum_cos = 0.0;
    double sum_sin = 0.0;
    double sum_cos_cos = 0.0;
    double sum_sin_sin = 0.0;
    double sum_cos_sin = 0.0;
    double sum_y = 0.0;
    double sum_y_cos = 0.0;
    double sum_y_sin = 0.0;
    double matrix[3][4];
    double solution[3];
    size_t i;

    for (i = 0; i < count; ++i) {
        double angle = omega * (double)i;
        double c = cos(angle);
        double s = sin(angle);
        double y = data[i];
        sum_cos += c;
        sum_sin += s;
        sum_cos_cos += c * c;
        sum_sin_sin += s * s;
        sum_cos_sin += c * s;
        sum_y += y;
        sum_y_cos += y * c;
        sum_y_sin += y * s;
    }

    matrix[0][0] = (double)count;
    matrix[0][1] = sum_cos;
    matrix[0][2] = sum_sin;
    matrix[0][3] = sum_y;
    matrix[1][0] = sum_cos;
    matrix[1][1] = sum_cos_cos;
    matrix[1][2] = sum_cos_sin;
    matrix[1][3] = sum_y_cos;
    matrix[2][0] = sum_sin;
    matrix[2][1] = sum_cos_sin;
    matrix[2][2] = sum_sin_sin;
    matrix[2][3] = sum_y_sin;

    for (int col = 0; col < 3; ++col) {
        int pivot = col;
        for (int row = col + 1; row < 3; ++row) {
            if (fabs(matrix[row][col]) > fabs(matrix[pivot][col])) {
                pivot = row;
            }
        }
        if (fabs(matrix[pivot][col]) < 1e-14) {
            return -1;
        }
        if (pivot != col) {
            for (int j = col; j < 4; ++j) {
                double tmp = matrix[col][j];
                matrix[col][j] = matrix[pivot][j];
                matrix[pivot][j] = tmp;
            }
        }
        for (int row = col + 1; row < 3; ++row) {
            double factor = matrix[row][col] / matrix[col][col];
            for (int j = col; j < 4; ++j) {
                matrix[row][j] -= factor * matrix[col][j];
            }
        }
    }

    for (int row = 2; row >= 0; --row) {
        double value = matrix[row][3];
        for (int col = row + 1; col < 3; ++col) {
            value -= matrix[row][col] * solution[col];
        }
        solution[row] = value / matrix[row][row];
    }

    {
        double sse = 0.0;
        for (i = 0; i < count; ++i) {
            double angle = omega * (double)i;
            double fit = solution[0] + solution[1] * cos(angle) +
                         solution[2] * sin(angle);
            double diff = data[i] - fit;
            sse += diff * diff;
        }
        *offset_out = solution[0];
        *cos_coeff_out = solution[1];
        *sin_coeff_out = solution[2];
        *sse_out = sse;
    }
    return 0;
}

/*
 * 对纯正弦采样序列 y[0..n-1]，存在恒等关系：
 *   y[i-1] + y[i+1] = 2*cos(omega)*y[i] + 2*(1-cos(omega))*offset
 * 把左式作为因变量、y[i] 作为自变量做一元线性回归，斜率为 2*cos(omega)。
 * 该估计不依赖初相位与直流偏置，也不需要迭代搜索频率。
 */
static int csm_feature_estimate_sine_omega(const double *data,
                                           size_t count,
                                           double *omega_out)
{
    double sum_y = 0.0;
    double sum_neighbor = 0.0;
    double sum_yy = 0.0;
    double sum_y_neighbor = 0.0;
    double denominator;
    double slope;
    double cos_omega;
    double omega;
    size_t pairs = count - 2;
    size_t i;

    if (count < CSM_FEATURE_SINE_MIN_SAMPLES) {
        return -1;
    }
    for (i = 1; i + 1 < count; ++i) {
        double y = data[i];
        double neighbor = data[i - 1] + data[i + 1];
        sum_y += y;
        sum_neighbor += neighbor;
        sum_yy += y * y;
        sum_y_neighbor += y * neighbor;
    }
    denominator = (double)pairs * sum_yy - sum_y * sum_y;
    if (!csm_feature_is_finite(denominator) || denominator <= 1e-18) {
        return -1;
    }
    slope = ((double)pairs * sum_y_neighbor - sum_y * sum_neighbor) / denominator;
    cos_omega = slope * 0.5;
    if (cos_omega > 1.0) {
        cos_omega = 1.0;
    } else if (cos_omega < -1.0) {
        cos_omega = -1.0;
    }
    omega = acos(cos_omega);
    if (!csm_feature_is_finite(omega) || omega <= 1e-9 ||
        omega >= CSM_FEATURE_PI - 1e-9) {
        return -1;
    }
    *omega_out = omega;
    return 0;
}

static int32_t csm_feature_analyze_wave(const double *data,
                                        size_t count,
                                        double sample_rate,
                                        double *amplitude,
                                        double *frequency,
                                        double *phase,
                                        double *offset,
                                        double *residual)
{
    double omega = 0.0;
    double offset_value = 0.0;
    double cos_coeff = 0.0;
    double sin_coeff = 0.0;
    double sse = 0.0;
    double amplitude_value;
    double phase_value;
    double frequency_value;
    double residual_value;

    if (csm_feature_estimate_sine_omega(data, count, &omega) != 0) {
        return CSM_MASSDATA_ERR_PARSE;
    }
    if (csm_feature_solve_sine_fit(data, count, omega, &offset_value, &cos_coeff,
                                   &sin_coeff, &sse) != 0) {
        return CSM_MASSDATA_ERR_PARSE;
    }

    amplitude_value = sqrt(cos_coeff * cos_coeff + sin_coeff * sin_coeff);
    phase_value = atan2(cos_coeff, sin_coeff);
    frequency_value = omega * sample_rate / CSM_FEATURE_TWO_PI;
    residual_value = sqrt(sse / (double)count);

    if (amplitude != NULL) {
        *amplitude = amplitude_value;
    }
    if (frequency != NULL) {
        *frequency = frequency_value;
    }
    if (phase != NULL) {
        *phase = phase_value;
    }
    if (offset != NULL) {
        *offset = offset_value;
    }
    if (residual != NULL) {
        *residual = residual_value;
    }
    return CSM_MASSDATA_OK;
}

int32_t csm_feature_generate_sine(int32_t sample_count,
                                  double sample_rate,
                                  double frequency,
                                  double amplitude,
                                  double offset,
                                  double phase,
                                  char *argument,
                                  int32_t argument_cap)
{
    int32_t status;
    unsigned char *data;
    size_t data_size;
    double omega;
    size_t i;

    if (argument == NULL || argument_cap <= 0) {
        return CSM_MASSDATA_ERR_INVALID_ARG;
    }
    status = csm_feature_validate_sine_parameters(sample_count, sample_rate,
                                                  frequency, amplitude, offset,
                                                  phase);
    if (status != CSM_MASSDATA_OK) {
        return status;
    }

    data_size = CSM_FEATURE_ARRAY_HEADER_SIZE + (size_t)sample_count * CSM_FEATURE_DOUBLE_SIZE;
    data = (unsigned char *)malloc(data_size);
    if (data == NULL) {
        return CSM_MASSDATA_ERR_NO_MEMORY;
    }

    omega = CSM_FEATURE_TWO_PI * frequency / sample_rate;
    csm_feature_write_big_endian(data, (uint32_t)sample_count, CSM_FEATURE_ARRAY_HEADER_SIZE);
    for (i = 0; i < (size_t)sample_count; ++i) {
        double value = offset + amplitude * sin(omega * (double)i + phase);
        uint64_t bits;
        memcpy(&bits, &value, sizeof(bits));
        csm_feature_write_big_endian(data + CSM_FEATURE_ARRAY_HEADER_SIZE + i * sizeof(bits),
                                     bits, sizeof(bits));
    }

    status = (int32_t)CSM_ConvertMassDataToArgumentWithDataType(
        data, data_size, CSM_FEATURE_SINE_DATA_TYPE, argument,
        (size_t)argument_cap);
    free(data);
    return status;
}

int32_t csm_feature_verify_sine(const char *argument,
                                double sample_rate,
                                double *amplitude,
                                double *frequency,
                                double *phase,
                                double *offset,
                                double *residual)
{
    csm_massdata_status_t status;
    char data_type[CSM_MASSDATA_MAX_DATATYPE_LEN];
    size_t size = 0;
    size_t copied = 0;
    double *data;
    unsigned char *raw;
    size_t count;
    int32_t result;
    size_t i;

    if (argument == NULL || !csm_feature_is_finite(sample_rate) ||
        sample_rate <= 0.0) {
        return CSM_MASSDATA_ERR_INVALID_ARG;
    }

    memset(data_type, 0, sizeof(data_type));
    status = CSM_MassDataDataTypeString(argument, NULL, 0, data_type,
                                        sizeof(data_type));
    if (status != CSM_MASSDATA_OK) {
        return (int32_t)status;
    }
    if (data_type[0] != '\0' &&
        strcmp(data_type, CSM_FEATURE_SINE_DATA_TYPE) != 0) {
        return CSM_MASSDATA_ERR_PARSE;
    }

    status = CSM_MassDataResolveArgument(argument, &size, NULL);
    if (status != CSM_MASSDATA_OK) {
        return (int32_t)status;
    }
    if (size < CSM_FEATURE_ARRAY_HEADER_SIZE +
                   (size_t)CSM_FEATURE_SINE_MIN_SAMPLES * CSM_FEATURE_DOUBLE_SIZE ||
        ((size - CSM_FEATURE_ARRAY_HEADER_SIZE) % CSM_FEATURE_DOUBLE_SIZE) != 0u) {
        return CSM_MASSDATA_ERR_PARSE;
    }

    raw = (unsigned char *)malloc(size);
    if (raw == NULL) {
        return CSM_MASSDATA_ERR_NO_MEMORY;
    }
    status = CSM_ConvertArgumentToMassData(argument, raw, size, &copied);
    if (status != CSM_MASSDATA_OK) {
        free(raw);
        return (int32_t)status;
    }
    if (copied != size) {
        free(raw);
        return CSM_MASSDATA_ERR_OVERWRITTEN;
    }

    count = (size - CSM_FEATURE_ARRAY_HEADER_SIZE) / CSM_FEATURE_DOUBLE_SIZE;
    if (csm_feature_read_big_endian(raw, CSM_FEATURE_ARRAY_HEADER_SIZE) != count ||
        count > INT32_MAX) {
        free(raw);
        return CSM_MASSDATA_ERR_PARSE;
    }
    data = (double *)malloc(count * sizeof(double));
    if (data == NULL) {
        free(raw);
        return CSM_MASSDATA_ERR_NO_MEMORY;
    }
    for (i = 0; i < count; ++i) {
        uint64_t bits = csm_feature_read_big_endian(
            raw + CSM_FEATURE_ARRAY_HEADER_SIZE + i * sizeof(bits), sizeof(bits));
        memcpy(&data[i], &bits, sizeof(bits));
        if (!csm_feature_is_finite(data[i])) {
            free(raw);
            free(data);
            return CSM_MASSDATA_ERR_PARSE;
        }
    }
    free(raw);

    result = csm_feature_analyze_wave(data, count, sample_rate, amplitude,
                                      frequency, phase, offset, residual);
    free(data);
    return result;
}
