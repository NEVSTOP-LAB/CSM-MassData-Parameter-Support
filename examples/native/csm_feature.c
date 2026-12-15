#include "csm_feature.h"

#include <limits.h>
#include <stddef.h>

int32_t csm_feature_write(const void *data,
                          int32_t data_size,
                          char *argument,
                          int32_t argument_cap)
{
    if (data_size < 0 || argument_cap <= 0) {
        return CSM_MASSDATA_ERR_INVALID_ARG;
    }
    return (int32_t)CSM_ConvertMassDataToArgument(
        data, (size_t)data_size, argument, (size_t)argument_cap);
}

int32_t csm_feature_size(const char *argument, int32_t *data_size)
{
    size_t size = 0;
    csm_massdata_status_t status;
    if (data_size == NULL) {
        return CSM_MASSDATA_ERR_INVALID_ARG;
    }
    status = CSM_MassDataResolveArgument(argument, &size);
    if (status != CSM_MASSDATA_OK) {
        return (int32_t)status;
    }
    if (size > (size_t)INT32_MAX) {
        return CSM_MASSDATA_ERR_INVALID_ARG;
    }
    *data_size = (int32_t)size;
    return CSM_MASSDATA_OK;
}

int32_t csm_feature_read(const char *argument,
                         void *data,
                         int32_t data_cap,
                         int32_t *data_size)
{
    size_t size = 0;
    csm_massdata_status_t status;
    if (data_cap < 0 || data_size == NULL) {
        return CSM_MASSDATA_ERR_INVALID_ARG;
    }
    status = CSM_ConvertArgumentToMassData(
        argument, data, (size_t)data_cap, &size);
    if (status != CSM_MASSDATA_OK) {
        return (int32_t)status;
    }
    if (size > (size_t)INT32_MAX) {
        return CSM_MASSDATA_ERR_INVALID_ARG;
    }
    *data_size = (int32_t)size;
    return CSM_MASSDATA_OK;
}
