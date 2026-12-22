#include "report.h"
#include <stdio.h>

size_t battery_report(char *line, size_t capacity, uint32_t seq, uint32_t ms,
                      bsp_battery_status_t status, const bsp_battery_sample_t *sample)
{
    if (!line || capacity < 6U) return 0U;
    const char *state = "ERROR";
    uint32_t raw = 0U, adc = 0U, bus = 0U;
    if (status == BSP_BATTERY_OK && sample) {
        state = "OK";
        raw = sample->raw;
        adc = sample->adc_mv;
        bus = sample->bus_mv;
    } else if (status == BSP_BATTERY_NOT_READY) {
        state = "WAIT";
    } else if (status == BSP_BATTERY_SATURATED) {
        state = "SAT";
    }

    int n = snprintf(line, capacity, "$BAT,1,%lu,%lu,%s,%lu,%lu,%lu,%lu",
                     (unsigned long)seq, (unsigned long)ms, state, (unsigned long)raw,
                     (unsigned long)adc, (unsigned long)bus,
                     (unsigned long)BSP_BATTERY_DEFAULT_REFERENCE_MV);
    if (n < 0 || (size_t)n > capacity - 6U) return 0U;
    uint8_t check = 0U;
    for (int i = 1; i < n; ++i) check ^= (uint8_t)line[i];
    static const char hex[] = "0123456789ABCDEF";
    line[n++] = '*';
    line[n++] = hex[check >> 4];
    line[n++] = hex[check & 15U];
    line[n++] = '\r';
    line[n++] = '\n';
    line[n] = '\0';
    return (size_t)n;
}
