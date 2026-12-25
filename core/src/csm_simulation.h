#ifndef CSM_SIMULATION_H
#define CSM_SIMULATION_H

#include <float.h>
#include <locale.h>
#include <math.h>

#define CSM_SIM_PREFIX "<MassData>Sim:"
#define CSM_SIM_MAX_COUNT 1000000u

_Static_assert(sizeof(double) == sizeof(uint64_t) && DBL_MANT_DIG == 53,
               "Simulation requires IEEE 754 binary64");
_Static_assert(sizeof(float) == sizeof(uint32_t) && FLT_MANT_DIG == 24,
               "Simulation requires IEEE 754 binary32");

typedef int32_t csm_massdata_sim_mode_t;
enum {
    CSM_SIM_SINE, CSM_SIM_RAMP, CSM_SIM_PULSE,
    CSM_SIM_TRIANGLE, CSM_SIM_SQUARE, CSM_SIM_SAWTOOTH, CSM_SIM_NOISE
};

typedef int32_t csm_sim_type_t;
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

typedef struct csm_sim_config_s {
    csm_massdata_sim_mode_t mode;
    csm_sim_type_t type;
    double amplitude, frequency, phase, offset, sample_rate;
    csm_massdata_sim_number_t start, step;
    uint32_t count, period, high, seed;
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

static int csm_sim_exact_integer(const char *begin, const char *end,
                                 uint64_t *magnitude, int32_t *negative)
{
    char digits[128];
    size_t count = 0u;
    size_t fraction = 0u;
    size_t first = 0u;
    uint64_t value = 0u;
    int sign = 0;
    int decimal = 0;
    int exponent = 0;
    int exponent_negative = 0;
    int shift;
    if (begin < end && (*begin == '+' || *begin == '-')) {
        sign = *begin == '-';
        ++begin;
    }
    if (begin == end) return 0;
    while (begin < end && *begin != 'e' && *begin != 'E') {
        if (*begin == '.') {
            if (decimal) return 0;
            decimal = 1;
            ++begin;
            continue;
        }
        if (*begin < '0' || *begin > '9' || count == sizeof(digits)) return 0;
        digits[count++] = *begin++;
        if (decimal) ++fraction;
    }
    if (count == 0u) return 0;
    if (begin < end) {
        ++begin;
        if (begin < end && (*begin == '+' || *begin == '-')) {
            exponent_negative = *begin == '-';
            ++begin;
        }
        if (begin == end) return 0;
        while (begin < end) {
            if (*begin < '0' || *begin > '9') return 0;
            if (exponent < 1000) exponent = exponent * 10 + (*begin - '0');
            ++begin;
        }
    }
    while (first < count && digits[first] == '0') ++first;
    if (first == count) {
        *magnitude = 0u;
        *negative = 0;
        return 1;
    }
    shift = (exponent_negative ? -exponent : exponent) - (int)fraction;
    if (shift < 0) {
        size_t remove = (size_t)-shift;
        if (remove > count - first) return 0;
        while (remove-- > 0u) {
            if (digits[--count] != '0') return 0;
        }
        shift = 0;
    }
    if ((size_t)shift > 20u || count - first + (size_t)shift > 20u) return 0;
    while (first < count) {
        unsigned digit;
        digit = (unsigned)(digits[first++] - '0');
        if (value > (UINT64_MAX - digit) / 10u) return 0;
        value = value * 10u + digit;
    }
    while (shift-- > 0) {
        if (value > UINT64_MAX / 10u) return 0;
        value *= 10u;
    }
    *magnitude = value;
    *negative = sign && value != 0u;
    return 1;
}

static int csm_sim_tag(const char *begin, size_t length)
{
    static const char *const names[][2] = {
        {"DataType", "DT"}, {"Amplitude", "Amp"}, {"Frequency", "Freq"},
        {"Phase", "Ph"}, {"Offset", "Off"}, {"SampleRate", "SR"},
        {"Count", "Cnt"}, {"Start", "St"}, {"Step", "Inc"},
        {"Period", "Per"}, {"High", "Hi"}, {"Seed", "Sd"}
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
    static const char *const names[] = {
        "Waveform", "1D DBL", "1D SGL", "1D I8", "1D I16", "1D I32", "1D I64",
        "1D U8", "1D U16", "1D U32", "1D U64", "1D Boolean"
    };
    return names[(int)type];
}

static size_t csm_sim_element_size(csm_sim_type_t type)
{
    switch (type) {
    case CSM_SIM_I8: case CSM_SIM_U8: case CSM_SIM_BOOLEAN: return 1u;
    case CSM_SIM_I16: case CSM_SIM_U16: return 2u;
    case CSM_SIM_SGL: case CSM_SIM_I32: case CSM_SIM_U32: return 4u;
    default: return 8u;
    }
}

static int csm_sim_integer_type(csm_sim_type_t type)
{
    return type >= CSM_SIM_I8 && type <= CSM_SIM_U64;
}

static csm_massdata_status_t csm_sim_validate(const csm_sim_config_t *config)
{
    double last;
    if (config->mode < CSM_SIM_SINE || config->mode > CSM_SIM_NOISE ||
        config->type < CSM_SIM_WAVEFORM || config->type > CSM_SIM_BOOLEAN ||
        config->count > CSM_SIM_MAX_COUNT ||
        (config->start.is_integer != 0 && config->start.is_integer != 1) ||
        (config->step.is_integer != 0 && config->step.is_integer != 1) ||
        (config->start.negative != 0 && config->start.negative != 1) ||
        (config->step.negative != 0 && config->step.negative != 1))
        return CSM_MASSDATA_ERR_INVALID_ARG;
    if (config->mode == CSM_SIM_PULSE) {
         return config->period != 0u && config->high <= config->period &&
             (config->type != CSM_SIM_WAVEFORM ||
              (isfinite(config->sample_rate) && config->sample_rate > 0.0 &&
               isfinite(1.0 / config->sample_rate))) ? CSM_MASSDATA_OK : CSM_MASSDATA_ERR_INVALID_ARG;
    }
    if (config->type == CSM_SIM_BOOLEAN) return CSM_MASSDATA_ERR_INVALID_ARG;
    if (config->mode != CSM_SIM_RAMP) {
        if (!isfinite(config->amplitude) || !isfinite(config->offset) ||
            fabs(config->offset) > DBL_MAX - fabs(config->amplitude) ||
            (config->type == CSM_SIM_SGL &&
             fabs(config->offset) > (double)FLT_MAX - fabs(config->amplitude)))
            return CSM_MASSDATA_ERR_INVALID_ARG;
        if ((config->mode != CSM_SIM_NOISE || config->type == CSM_SIM_WAVEFORM) &&
            (!isfinite(config->sample_rate) || config->sample_rate <= 0.0 ||
             !isfinite(1.0 / config->sample_rate)))
            return CSM_MASSDATA_ERR_INVALID_ARG;
        if (config->mode != CSM_SIM_NOISE &&
            (!isfinite(config->frequency) || !isfinite(config->phase) ||
             !isfinite(config->frequency / config->sample_rate) ||
             !isfinite(config->phase + 6.2831853071795864769 *
                       (config->frequency / config->sample_rate) * (double)config->count)))
            return CSM_MASSDATA_ERR_INVALID_ARG;
        return CSM_MASSDATA_OK;
    }
    if (!isfinite(config->start.value) || !isfinite(config->step.value) ||
        (config->type == CSM_SIM_WAVEFORM &&
         (!isfinite(config->sample_rate) || config->sample_rate <= 0.0 ||
          !isfinite(1.0 / config->sample_rate))))
        return CSM_MASSDATA_ERR_INVALID_ARG;
    if (config->count > 0u) {
        last = config->start.value + (double)(config->count - 1u) * config->step.value;
        if (!isfinite(last) || (config->type == CSM_SIM_SGL &&
            (fabs(config->start.value) > FLT_MAX || fabs(last) > FLT_MAX)))
            return CSM_MASSDATA_ERR_INVALID_ARG;
    }
    return CSM_MASSDATA_OK;
}

static csm_massdata_status_t csm_sim_extract_type(const char *argument, char *type, size_t cap)
{
    const char *end = strchr(argument + sizeof(CSM_SIM_PREFIX) - 1u, ';');
    int found = 0;
    while (end != NULL && *end == ';') {
        const char *begin = end + 1;
        const char *separator;
        const char *key_end;
        const char *value_begin;
        const char *value_end;
        size_t length;
        end = strchr(begin, ';');
        if (end == NULL) end = begin + strlen(begin);
        separator = memchr(begin, ':', (size_t)(end - begin));
        if (separator == NULL) return CSM_MASSDATA_ERR_PARSE;
        key_end = separator;
        csm_sim_trim(&begin, &key_end);
        if (csm_sim_tag(begin, (size_t)(key_end - begin)) != 0) continue;
        if (found) continue;
        value_begin = separator + 1;
        value_end = end;
        csm_sim_trim(&value_begin, &value_end);
        length = (size_t)(value_end - value_begin);
        if (length == 0u || length >= cap) return CSM_MASSDATA_ERR_PARSE;
        memcpy(type, value_begin, length);
        type[length] = '\0';
        found = 1;
    }
    return found ? CSM_MASSDATA_OK : CSM_MASSDATA_ERR_PARSE;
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
    else if (csm_sim_equal(begin, (size_t)(mode_end - begin), "Triangle")) config->mode = CSM_SIM_TRIANGLE;
    else if (csm_sim_equal(begin, (size_t)(mode_end - begin), "Square")) config->mode = CSM_SIM_SQUARE;
    else if (csm_sim_equal(begin, (size_t)(mode_end - begin), "Sawtooth")) config->mode = CSM_SIM_SAWTOOTH;
    else if (csm_sim_equal(begin, (size_t)(mode_end - begin), "Noise")) config->mode = CSM_SIM_NOISE;
    else return CSM_MASSDATA_ERR_PARSE;
    if (requested_type != NULL) {
        int type;
        size_t length = strlen(requested_type);
        for (type = 0; type <= (int)CSM_SIM_BOOLEAN; ++type) {
            if (csm_sim_equal(requested_type, length, csm_sim_type_name((csm_sim_type_t)type)))
                break;
        }
        if (type > (int)CSM_SIM_BOOLEAN &&
            csm_sim_equal(requested_type, length, "1D Double Float")) type = CSM_SIM_DBL;
        if (type > (int)CSM_SIM_BOOLEAN) return CSM_MASSDATA_ERR_INVALID_ARG;
        config->type = (csm_sim_type_t)type;
    } else return CSM_MASSDATA_ERR_INVALID_ARG;
    config->amplitude = 1.0;
    config->frequency = 10.0;
    config->sample_rate = 1000.0;
    config->count = 1000u;
    config->step.value = 1.0;
    config->step.magnitude = 1u;
    config->start.is_integer = 1;
    config->step.is_integer = 1;
    config->period = 100u;
    config->high = 50u;
    config->seed = 1u;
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
        if (tag < 0) return CSM_MASSDATA_ERR_PARSE;
        if ((seen & (1u << tag)) != 0u) {
            if (tag == 0) continue;
            return CSM_MASSDATA_ERR_PARSE;
        }
        seen |= 1u << tag;
        if (tag == 0) {
            if (!csm_sim_equal(value_begin, (size_t)(value_end - value_begin), requested_type))
                return CSM_MASSDATA_ERR_PARSE;
            continue;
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
        case 11:
            if (number < 0.0 || number > (tag == 6 ? CSM_SIM_MAX_COUNT : UINT32_MAX) ||
                floor(number) != number)
                return CSM_MASSDATA_ERR_PARSE;
            if (tag == 6) config->count = (uint32_t)number;
            else if (tag == 9) config->period = (uint32_t)number;
            else if (tag == 10) config->high = (uint32_t)number;
            else config->seed = (uint32_t)number;
            break;
        case 7:
            config->start.value = number;
            config->start.is_integer = csm_sim_exact_integer(value_begin, value_end,
                                        &config->start.magnitude, &config->start.negative);
            break;
        case 8:
            config->step.value = number;
            config->step.is_integer = csm_sim_exact_integer(value_begin, value_end,
                                       &config->step.magnitude, &config->step.negative);
            break;
        default: return CSM_MASSDATA_ERR_PARSE;
        }
    }
    if (config->mode == CSM_SIM_SINE || config->mode == CSM_SIM_TRIANGLE ||
        config->mode == CSM_SIM_SQUARE || config->mode == CSM_SIM_SAWTOOTH) {
        allowed = 0x7fu;
    } else if (config->mode == CSM_SIM_RAMP) {
        allowed = 1u | (1u << 5) | (1u << 6) | (1u << 7) | (1u << 8);
        if (config->type != CSM_SIM_WAVEFORM && (seen & (1u << 5)) != 0u)
            return CSM_MASSDATA_ERR_PARSE;
    } else if (config->mode == CSM_SIM_PULSE) {
        allowed = 1u | (1u << 6) | (1u << 9) | (1u << 10);
        if (config->type == CSM_SIM_WAVEFORM) allowed |= 1u << 5;
    } else {
        allowed = 1u | (1u << 1) | (1u << 4) | (1u << 6) | (1u << 11);
        if (config->type == CSM_SIM_WAVEFORM) allowed |= 1u << 5;
    }
    if ((seen & ~allowed) != 0u) return CSM_MASSDATA_ERR_PARSE;
    return csm_sim_validate(config) == CSM_MASSDATA_OK ? CSM_MASSDATA_OK : CSM_MASSDATA_ERR_PARSE;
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

static void csm_sim_write_float(unsigned char *output, double value)
{
    float converted = (float)value;
    uint32_t bits;
    memcpy(&bits, &converted, sizeof(bits));
    csm_sim_write_be(output, bits, sizeof(bits));
}

static uint64_t csm_sim_integer_from_double(double value, unsigned bits, int is_signed)
{
    double rounded = round(value);
    double limit = ldexp(1.0, is_signed ? (int)bits - 1 : (int)bits);
    uint64_t mask = bits == 64u ? UINT64_MAX : (UINT64_C(1) << bits) - 1u;
    if (is_signed) {
        uint64_t sign_bit = UINT64_C(1) << (bits - 1u);
        if (rounded <= -limit) return sign_bit;
        if (rounded >= limit) return sign_bit - 1u;
        return (uint64_t)(int64_t)rounded & mask;
    }
    if (rounded <= 0.0) return 0u;
    if (rounded >= limit) return mask;
    return (uint64_t)rounded;
}

static uint64_t csm_sim_integer_ramp(const csm_sim_config_t *config, uint32_t index,
                                     unsigned bits, int is_signed)
{
    uint64_t low_product = (config->step.magnitude & UINT64_C(0xffffffff)) * index;
    uint64_t high_product = (config->step.magnitude >> 32) * index;
    uint64_t low = low_product + (high_product << 32);
    uint64_t high = (high_product >> 32) + (low < low_product ? 1u : 0u);
    int negative = config->step.negative;
    uint64_t mask = bits == 64u ? UINT64_MAX : (UINT64_C(1) << bits) - 1u;

    if (config->start.negative == config->step.negative) {
        uint64_t previous = low;
        low += config->start.magnitude;
        high += low < previous ? 1u : 0u;
    } else if (high != 0u || low >= config->start.magnitude) {
        uint64_t previous = low;
        low -= config->start.magnitude;
        high -= previous < config->start.magnitude ? 1u : 0u;
    } else {
        low = config->start.magnitude - low;
        negative = config->start.negative;
    }
    if (is_signed) {
        uint64_t sign_bit = UINT64_C(1) << (bits - 1u);
        uint64_t maximum = negative ? sign_bit : sign_bit - 1u;
        if (high != 0u || low > maximum) low = maximum;
        return negative ? (UINT64_C(0) - low) & mask : low;
    }
    if (negative) return 0u;
    return high != 0u || low > mask ? mask : low;
}

static void csm_sim_generate(const csm_sim_config_t *config, unsigned char *output)
{
    static const unsigned char empty_variant[20] = {
        0x26, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x04,
        0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    };
    uint32_t index;
    size_t position = 0u;
    size_t element_size = csm_sim_element_size(config->type);
    int is_integer = csm_sim_integer_type(config->type);
    int is_signed = config->type >= CSM_SIM_I8 && config->type <= CSM_SIM_I64;
    uint32_t noise_state = config->seed;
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
        double value;
        if (config->mode == CSM_SIM_PULSE) {
            value = (double)(index % config->period < config->high);
        } else if (config->mode == CSM_SIM_RAMP) {
            value = config->start.value + (double)index * config->step.value;
        } else if (config->mode == CSM_SIM_SINE) {
            value = config->offset + config->amplitude * sin(config->phase + angle_step * index);
        } else if (config->mode == CSM_SIM_NOISE) {
            noise_state = noise_state * UINT32_C(1664525) + UINT32_C(1013904223);
            value = config->offset + config->amplitude * ((double)noise_state / 2147483648.0 - 1.0);
        } else {
            double cycle = fmod(config->phase / 6.2831853071795864769 +
                                (config->frequency / config->sample_rate) * index, 1.0);
            double shape;
            if (cycle < 0.0) cycle += 1.0;
            if (config->mode == CSM_SIM_TRIANGLE) shape = 1.0 - 4.0 * fabs(cycle - 0.5);
            else if (config->mode == CSM_SIM_SQUARE) shape = cycle < 0.5 ? 1.0 : -1.0;
            else shape = 2.0 * cycle - 1.0;
            value = config->offset + config->amplitude * shape;
        }
        if (config->type == CSM_SIM_BOOLEAN) {
            output[position++] = (unsigned char)value;
        } else {
            if (is_integer) {
                uint64_t converted = config->mode == CSM_SIM_RAMP &&
                                     config->start.is_integer && config->step.is_integer ?
                    csm_sim_integer_ramp(config, index, (unsigned)element_size * 8u, is_signed) :
                    csm_sim_integer_from_double(value, (unsigned)element_size * 8u, is_signed);
                csm_sim_write_be(output + position,
                                 converted, element_size);
                position += element_size;
            } else if (config->type == CSM_SIM_SGL) {
                csm_sim_write_float(output + position, value);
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