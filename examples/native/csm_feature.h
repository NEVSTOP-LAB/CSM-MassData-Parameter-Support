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

/*
 * 示例功能库把数据放入共享区域，返回 MassData 参数。
 * 尺寸使用 int32，与 LabVIEW 的连接器类型直接对应；超过 INT32_MAX 返回无效参数。
 */
CSM_FEATURE_API int32_t csm_feature_write(const void *data,
                                          int32_t data_size,
                                          char *argument,
                                          int32_t argument_cap);

CSM_FEATURE_API int32_t csm_feature_size(const char *argument, int32_t *data_size);

CSM_FEATURE_API int32_t csm_feature_read(const char *argument,
                                         void *data,
                                         int32_t data_cap,
                                         int32_t *data_size);

#ifdef __cplusplus
}
#endif

#endif
