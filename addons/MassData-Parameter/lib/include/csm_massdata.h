#ifndef CSM_MASSDATA_H
#define CSM_MASSDATA_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * 线程安全约定：
 * - 所有导出函数均可从同一进程的任意线程并发调用。
 * - 输入与输出缓冲区归调用者所有，并发调用不得共享同一缓冲区。
 * - 读取可并行；写入和容量调整独占执行；并发调用结果与某个串行执行顺序一致。
 * - 进程退出期间访问共享区域的新调用返回 CSM_MASSDATA_ERR_IO。
 * - POSIX fork() 出的子进程在首次调用时重新附加到同一区域。
 * - CSM_SimulateMassData 按传入的数据类型生成数据，不访问共享缓存。
 * - 模拟参数与长度查询的具体约定见 docs/c-abi.md。
 */

#if defined(_WIN32)
#  if defined(CSM_MASSDATA_BUILD)
#    define CSM_MASSDATA_API __declspec(dllexport)
#  else
#    define CSM_MASSDATA_API __declspec(dllimport)
#  endif
#else
#  define CSM_MASSDATA_API __attribute__((visibility("default")))
#endif

#define CSM_MASSDATA_ABI_VERSION          2u
#define CSM_MASSDATA_DEFAULT_CACHE_SIZE   ((size_t)50000000u)
#define CSM_MASSDATA_MAX_ARGUMENT_LEN     256u
#define CSM_MASSDATA_MAX_DATATYPE_LEN     128u

typedef int32_t csm_massdata_status_t;

enum {
    CSM_MASSDATA_OK                   =  0,
    CSM_MASSDATA_ERR_INVALID_ARG      = -1,
    CSM_MASSDATA_ERR_BUFFER_TOO_SMALL = -2,
    CSM_MASSDATA_ERR_PARSE            = -3,
    CSM_MASSDATA_ERR_OVERWRITTEN      = -4,
    CSM_MASSDATA_ERR_CACHE_TOO_SMALL  = -5,
    CSM_MASSDATA_ERR_NO_MEMORY        = -6,
    CSM_MASSDATA_ERR_IO               = -7,
    CSM_MASSDATA_ERR_ABI_MISMATCH     = -8,
    CSM_MASSDATA_ERR_ARENA_NAME       = -9
};

typedef struct csm_massdata_operation_s {
    int32_t start;
    int32_t size;
    int32_t total;
} csm_massdata_operation_t;

typedef int32_t csm_massdata_sim_mode_t;
enum { CSM_SIM_SINE, CSM_SIM_RAMP, CSM_SIM_PULSE };

typedef int32_t csm_massdata_sim_type_t;
enum {
    CSM_SIM_WAVEFORM, CSM_SIM_DBL, CSM_SIM_SGL,
    CSM_SIM_I8, CSM_SIM_I16, CSM_SIM_I32, CSM_SIM_I64,
    CSM_SIM_U8, CSM_SIM_U16, CSM_SIM_U32, CSM_SIM_U64, CSM_SIM_BOOLEAN
};

typedef struct csm_massdata_sim_number_s {
    double value;
    uint64_t magnitude;
    int32_t is_integer;
    int32_t negative;
} csm_massdata_sim_number_t;

typedef struct csm_massdata_sim_parameters_s {
    csm_massdata_sim_mode_t mode;
    csm_massdata_sim_type_t type;
    double amplitude, frequency, phase, offset, sample_rate;
    csm_massdata_sim_number_t start, step;
    uint32_t count, period, high;
} csm_massdata_sim_parameters_t;

CSM_MASSDATA_API csm_massdata_status_t CSM_ConfigMassDataParameterCacheSize(int32_t size,
                                                                             int32_t reset);

CSM_MASSDATA_API csm_massdata_status_t CSM_ConvertMassDataToArgument(const void *data,
                                                                      size_t data_size,
                                                                      char *argument,
                                                                      size_t argument_cap);

CSM_MASSDATA_API csm_massdata_status_t CSM_ConvertMassDataToArgumentWithDataType(const void *data,
                                                                                  size_t data_size,
                                                                                  const char *data_type,
                                                                                  char *argument,
                                                                                  size_t argument_cap);

CSM_MASSDATA_API csm_massdata_status_t CSM_ConvertArgumentToMassData(const char *argument,
                                                                      void *data,
                                                                      size_t data_cap,
                                                                      size_t *data_size_out);

CSM_MASSDATA_API csm_massdata_status_t CSM_SimulateMassData(const csm_massdata_sim_parameters_t *parameters,
                                                            void *data,
                                                            size_t data_cap,
                                                            size_t *data_size_out);

CSM_MASSDATA_API csm_massdata_status_t CSM_MassDataResolveArgument(const char *argument,
                                                                   size_t *data_size_out);

CSM_MASSDATA_API csm_massdata_status_t CSM_MassDataDataTypeString(const char *argument,
                                                                  char *argument_dup,
                                                                  size_t argument_dup_cap,
                                                                  char *data_type,
                                                                  size_t data_type_cap);

CSM_MASSDATA_API csm_massdata_status_t CSM_MassDataParameterStatus(csm_massdata_operation_t *active_read,
                                                                   csm_massdata_operation_t *active_write,
                                                                   int32_t *cache_size);

CSM_MASSDATA_API csm_massdata_status_t CSM_MassDataGetArenaInfo(uint64_t *capacity,
                                                                 uint64_t *generation,
                                                                 uint64_t *write_total,
                                                                 uint64_t *oldest,
                                                                 uint64_t *instance_id);

CSM_MASSDATA_API uint32_t CSM_MassDataGetAbiVersion(void);

#ifdef __cplusplus
}
#endif

#endif
