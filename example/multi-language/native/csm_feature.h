#ifndef CSM_FEATURE_H
#define CSM_FEATURE_H

#include "csm_massdata.h"

#include <stdint.h>

#ifdef _WIN32
#  if defined(CSM_FEATURE_BUILD)
#    define CSM_FEATURE_API __declspec(dllexport)
#  else
#    define CSM_FEATURE_API __declspec(dllimport)
#  endif
#else
#  define CSM_FEATURE_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define CSM_FEATURE_SINE_DATA_TYPE "1D DBL"
#define CSM_FEATURE_SINE_MIN_SAMPLES 4
#define CSM_FEATURE_SINE_RESULT_COUNT 5

/*
 * 生成一帧正弦波写入共享区域，返回带 DataType:1D DBL 的 MassData 参数。
 *
 * 波形按 x[i] = offset + amplitude * sin(2*pi*frequency*i/sample_rate + phase)
 * 生成，phase 使用弧度。参数范围：
 *   sample_count >= 4
 *   sample_rate > 0
 *   0 < frequency < sample_rate / 2
 *   amplitude >= 0，且 amplitude、offset、phase 为有限值
 * argument 由调用方分配，至少提供 argument_cap 字节；返回参数以 NUL 结尾。
 * 返回值是共享核心状态码，0 表示成功。
 */
CSM_FEATURE_API int32_t csm_feature_generate_sine(int32_t sample_count,
                                                  double sample_rate,
                                                  double frequency,
                                                  double amplitude,
                                                  double offset,
                                                  double phase,
                                                  char *argument,
                                                  int32_t argument_cap);

/*
 * 从 MassData 参数读取 1D DBL 波形，拟合正弦波参数。
 *
 * 数据采用 LabVIEW 扁平化数组格式：大端 I32 元素数及大端 DBL 元素。
 * argument 可为带 DataType:1D DBL 或不带 DataType 的参数；若带 DataType，
 * 仅接受 1D DBL。sample_rate 用于把归一化频率换算为 Hz。
 * amplitude/frequency/phase/offset/residual 均可为空指针；residual 为拟合残差
 * 的 RMS（与波形同单位）。phase 规范化到 [-pi, pi]。
 * 返回共享核心状态码；数组长度与数据不匹配、不足 4 个样本、包含非有限值或
 * 拟合失败时返回 ERR_PARSE，调用参数无效时返回 ERR_INVALID_ARG。
 */
CSM_FEATURE_API int32_t csm_feature_verify_sine(const char *argument,
                                                double sample_rate,
                                                double *amplitude,
                                                double *frequency,
                                                double *phase,
                                                double *offset,
                                                double *residual);

#ifdef __cplusplus
}
#endif

#endif
