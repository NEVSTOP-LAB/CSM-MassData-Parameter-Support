#ifndef CSM_SIMULATION_H
#define CSM_SIMULATION_H

#include <float.h>
#include <locale.h>
#include <math.h>

#define CSM_SIM_PREFIX "<MassData>Sim:"
#define CSM_SIM_MAX_COUNT 1000000u

_Static_assert(sizeof(double) == sizeof(uint64_t) && DBL_MANT_DIG == 53,
               "Simulation requires IEEE 754 binary64");

typedef enum csm_sim_mode_e {
    CSM_SIM_SINE, CSM_SIM_RAMP, CSM_SIM_PULSE
} csm_sim_mode_t;

typedef enum csm_sim_type_e {
    CSM_SIM_WAVEFORM, CSM_SIM_DBL, CSM_SIM_I32, CSM_SIM_BOOLEAN
} csm_sim_type_t;

typedef struct csm_sim_config_s {
    csm_sim_mode_t mode;
    csm_sim_type_t type;
    double amplitude, frequency, phase, offset, sample_rate, start, step;
    uint32_t count, period, high;
    size_t size;
} csm_sim_config_t;

static int csm_sim_equal(const char *text, size_t length, const char *expected)
{
    size_t index;
    for (index = 0; index < length && expected[index] != '\0'; ++index) {
        unsigned char actual = (unsigned char)text[index];
        unsigned char other = (unsigned char)expected[index];
        if (actual >= 'A' && actual <= 'Z') actual = (unsigned char)(actual + ('a' - 'A'));
        if (other >= 'A' && other <= 'Z') other = (unsigned char)(other + ('a' - 'A'));
        if (actual != other) return 0;
    }
    return index == length && expected[index] == '\0';
}

static void csm_sim_trim(const char **begin, const char **end)
{
    while (*begin < *end && (**begin == ' ' || **begin == '\t')) ++*begin;
    while (*end > *begin && ((*end)[-1] == ' ' || (*end)[-1] == '\t')) --*end;
}

static int csm_sim_number(const char *begin, const char *end, double *value)
{
    char buffer[128];
    char *tail;
    size_t length = (size_t)(end - begin);
    size_t index;
    double result;
    int range_error;
#if defined(_WIN32)
    _locale_t locale;
#else
    locale_t locale;
#endif
    if (length == 0u || length >= sizeof(buffer)) return 0;
    for (index = 0; index < length; ++index) {
        char ch = begin[index];
        if (!((ch >= '0' && ch <= '9') || ch == '+' || ch == '-' ||
              ch == '.' || ch == 'e' || ch == 'E')) return 0;
    }
    memcpy(buffer, begin, length);
    buffer[length] = '\0';
#if defined(_WIN32)
    locale = _create_locale(LC_NUMERIC, "C");
    if (locale == NULL) return 0;
    errno = 0;
    result = _strtod_l(buffer, &tail, locale);
    range_error = errno == ERANGE;
    _free_locale(locale);
#else
    locale = newlocale(LC_NUMERIC_MASK, "C", (locale_t)0);
    if (locale == (locale_t)0) return 0;
    errno = 0;
    result = strtod_l(buffer, &tail, locale);
    range_error = errno == ERANGE;
    freelocale(locale);
#endif
    if (tail != buffer + length || range_error || !isfinite(result)) return 0;
    *value = result;
    return 1;
}

static int csm_sim_tag(const char *begin, size_t length)
{
    static const char *const names[][2] = {
        {"DataType", "DT"}, {"Amplitude", "Amp"}, {"Frequency", "Freq"},
        {"Phase", "Ph"}, {"Offset", "Off"}, {"SampleRate", "SR"},
        {"Count", "Cnt"}, {"Start", "St"}, {"Step", "Inc"},
        {"Period", "Per"}, {"High", "Hi"}
    };
    size_t index;
    for (index = 0; index < sizeof(names) / sizeof(names[0]); ++index) {
        if (csm_sim_equal(begin, length, names[index][0]) ||
            csm_sim_equal(begin, length, names[index][1])) return (int)index;
    }
    return -1;
}

static const char *csm_sim_type_name(csm_sim_type_t type)
{
    static const char *const names[] = {"Waveform", "1D DBL", "1D I32", "1D Boolean"};
    return names[(int)type];
}

static csm_massdata_status_t csm_sim_parse(const char *argument, const char *requested_type,
                                          csm_sim_config_t *config)
{
    const char *begin = argument + sizeof(CSM_SIM_PREFIX) - 1u;
    const char *end = strchr(begin, ';');
    const char *mode_end;
    unsigned seen = 0u;
    unsigned allowed;
    if (end == NULL) end = begin + strlen(begin);
    mode_end = end;
    csm_sim_trim(&begin, &mode_end);
    memset(config, 0, sizeof(*config));
    if (csm_sim_equal(begin, (size_t)(mode_end - begin), "Sine")) config->mode = CSM_SIM_SINE;
    else if (csm_sim_equal(begin, (size_t)(mode_end - begin), "Ramp")) config->mode = CSM_SIM_RAMP;
    else if (csm_sim_equal(begin, (size_t)(mode_end - begin), "Pulse")) config->mode = CSM_SIM_PULSE;
    else return CSM_MASSDATA_ERR_PARSE;
    if (requested_type != NULL) {
        int type;
        size_t length = strlen(requested_type);
        for (type = 0; type <= (int)CSM_SIM_BOOLEAN; ++type) {
            if (csm_sim_equal(requested_type, length, csm_sim_type_name((csm_sim_type_t)type)))
                break;
        }
        if (type > (int)CSM_SIM_BOOLEAN) return CSM_MASSDATA_ERR_INVALID_ARG;
        config->type = (csm_sim_type_t)type;
    } else return CSM_MASSDATA_ERR_INVALID_ARG;
    config->amplitude = 1.0;
    config->frequency = 10.0;
    config->sample_rate = 1000.0;
    config->count = 1000u;
    config->step = 1.0;
    config->period = 100u;
    config->high = 50u;
    while (*end == ';') {
        const char *separator;
        const char *key_end;
        const char *value_begin;
        const char *value_end;
        int tag;
        double number;
        begin = end + 1;
        end = strchr(begin, ';');
        if (end == NULL) end = begin + strlen(begin);
        separator = memchr(begin, ':', (size_t)(end - begin));
        if (separator == NULL) return CSM_MASSDATA_ERR_PARSE;
        key_end = separator;
        csm_sim_trim(&begin, &key_end);
        value_begin = separator + 1;
        value_end = end;
        csm_sim_trim(&value_begin, &value_end);
        tag = csm_sim_tag(begin, (size_t)(key_end - begin));
        if (tag < 0 || (seen & (1u << tag)) != 0u) return CSM_MASSDATA_ERR_PARSE;
        seen |= 1u << tag;
        if (tag == 0) {
            return CSM_MASSDATA_ERR_PARSE;
        }
        if (!csm_sim_number(value_begin, value_end, &number)) return CSM_MASSDATA_ERR_PARSE;
        switch (tag) {
        case 1: config->amplitude = number; break;
        case 2: config->frequency = number; break;
        case 3: config->phase = number; break;
        case 4: config->offset = number; break;
        case 5: config->sample_rate = number; break;
        case 6:
        case 9:
        case 10:
            if (number < 0.0 || number > (tag == 6 ? CSM_SIM_MAX_COUNT : UINT32_MAX) ||
                floor(number) != number)
                return CSM_MASSDATA_ERR_PARSE;
            if (tag == 6) config->count = (uint32_t)number;
            else if (tag == 9) config->period = (uint32_t)number;
            else config->high = (uint32_t)number;
            break;
        case 7: config->start = number; break;
        case 8: config->step = number; break;
        default: return CSM_MASSDATA_ERR_PARSE;
        }
    }
    if (config->mode == CSM_SIM_SINE) {
        allowed = 0x7fu;
        if (config->type != CSM_SIM_WAVEFORM && config->type != CSM_SIM_DBL)
            return CSM_MASSDATA_ERR_PARSE;
        if (config->sample_rate <= 0.0 || !isfinite(1.0 / config->sample_rate) ||
            fabs(config->offset) > DBL_MAX - fabs(config->amplitude) ||
            !isfinite(config->frequency / config->sample_rate) ||
            !isfinite(config->phase + 6.2831853071795864769 *
                      (config->frequency / config->sample_rate) * (double)config->count))
            return CSM_MASSDATA_ERR_PARSE;
    } else if (config->mode == CSM_SIM_RAMP) {
        allowed = 1u | (1u << 5) | (1u << 6) | (1u << 7) | (1u << 8);
        if (config->type == CSM_SIM_BOOLEAN || config->sample_rate <= 0.0 ||
            !isfinite(1.0 / config->sample_rate) ||
            (config->type != CSM_SIM_WAVEFORM && (seen & (1u << 5)) != 0u))
            return CSM_MASSDATA_ERR_PARSE;
        if (config->type == CSM_SIM_I32 &&
            (config->start < INT32_MIN || config->start > INT32_MAX ||
             config->step < INT32_MIN || config->step > INT32_MAX ||
             floor(config->start) != config->start || floor(config->step) != config->step))
            return CSM_MASSDATA_ERR_PARSE;
        if (config->count > 0u) {
            double last = config->start + (double)(config->count - 1u) * config->step;
            if (!isfinite(last) || (config->type == CSM_SIM_I32 &&
                (last < INT32_MIN || last > INT32_MAX))) return CSM_MASSDATA_ERR_PARSE;
        }
    } else {
        allowed = 1u | (1u << 6) | (1u << 9) | (1u << 10);
        if (config->type != CSM_SIM_BOOLEAN || config->period == 0u ||
            config->high > config->period) return CSM_MASSDATA_ERR_PARSE;
    }
    if ((seen & ~allowed) != 0u) return CSM_MASSDATA_ERR_PARSE;
    config->size = (config->type == CSM_SIM_WAVEFORM ? 57u : 4u) +
        (size_t)config->count * (config->type == CSM_SIM_BOOLEAN ? 1u :
                                config->type == CSM_SIM_I32 ? 4u : 8u);
    return CSM_MASSDATA_OK;
}

static void csm_sim_write_be(unsigned char *output, uint64_t value, size_t length)
{
    size_t index;
    for (index = 0; index < length; ++index) {
        output[length - index - 1u] = (unsigned char)(value & 0xffu);
        value >>= 8;
    }
}

static void csm_sim_write_double(unsigned char *output, double value)
{
    uint64_t bits;
    memcpy(&bits, &value, sizeof(bits));
    csm_sim_write_be(output, bits, sizeof(bits));
}

static void csm_sim_generate(const csm_sim_config_t *config, unsigned char *output)
{
    static const unsigned char empty_variant[20] = {
        0x26, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x04,
        0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    };
    uint32_t index;
    size_t position = 0u;
    double angle_step = config->mode == CSM_SIM_SINE ?
        6.2831853071795864769 * (config->frequency / config->sample_rate) : 0.0;
    if (config->type == CSM_SIM_WAVEFORM) {
        memset(output, 0, 16u);
        csm_sim_write_double(output + 16u, 1.0 / config->sample_rate);
        position = 24u;
    }
    csm_sim_write_be(output + position, config->count, 4u);
    position += 4u;
    for (index = 0; index < config->count; ++index) {
        if (config->mode == CSM_SIM_PULSE) {
            output[position++] = (unsigned char)(index % config->period < config->high);
        } else {
            double value = config->mode == CSM_SIM_SINE ?
                config->offset + config->amplitude * sin(config->phase + angle_step * index) :
                config->start + (double)index * config->step;
            if (config->type == CSM_SIM_I32) {
                csm_sim_write_be(output + position, (uint32_t)(int32_t)value, 4u);
                position += 4u;
            } else {
                csm_sim_write_double(output + position, value);
                position += 8u;
            }
        }
    }
    if (config->type == CSM_SIM_WAVEFORM) {
        memset(output + position, 0, 9u);
        memcpy(output + position + 9u, empty_variant, sizeof(empty_variant));
    }
}

static int csm_sim_is_argument(const char *argument)
{
    return argument != NULL && strncmp(argument, CSM_SIM_PREFIX, sizeof(CSM_SIM_PREFIX) - 1u) == 0;
}

#endif