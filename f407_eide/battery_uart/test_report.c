#include "report.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void check(uint32_t seq, uint32_t ms, bsp_battery_status_t status,
                  const bsp_battery_sample_t *sample, const char *expected)
{
    char line[BATTERY_LINE_SIZE];
    const size_t length = strlen(expected);
    assert(battery_report(line, sizeof(line), seq, ms, status, sample) == length);
    assert(strcmp(line, expected) == 0);
    assert(battery_report(line, length, seq, ms, status, sample) == 0U);
    assert(battery_report(line, length + 1U, seq, ms, status, sample) == length);
    assert(strcmp(line, expected) == 0);
}

int main(void)
{
    const bsp_battery_sample_t prior = {1800U, 1451U, 23395U, 3300U};
    const bsp_battery_sample_t high = {4094U, 3299U, 53210U, 3300U};
    check(0, 0, BSP_BATTERY_NOT_READY, &prior, "$BAT,1,0,0,WAIT,0,0,0,3300*5D\r\n");
    check(4, 1000, BSP_BATTERY_OK, &prior, "$BAT,1,4,1000,OK,1800,1451,23395,3300*61\r\n");
    check(5, 1250, BSP_BATTERY_SATURATED, &prior, "$BAT,1,5,1250,SAT,0,0,0,3300*23\r\n");
    const bsp_battery_status_t failures[] = {
        BSP_BATTERY_BUSY, BSP_BATTERY_TIMEOUT, BSP_BATTERY_ADC_ERROR,
        BSP_BATTERY_INVALID_ARGUMENT, BSP_BATTERY_NOT_INITIALIZED
    };
    for (size_t i = 0; i < sizeof(failures) / sizeof(*failures); ++i) {
        check(6, 1500, failures[i], &prior, "$BAT,1,6,1500,ERROR,0,0,0,3300*3C\r\n");
    }
    check(UINT32_MAX, UINT32_MAX, BSP_BATTERY_OK, &high,
          "$BAT,1,4294967295,4294967295,OK,4094,3299,53210,3300*5F\r\n");
    assert(!battery_report(NULL, 0, 0, 0, BSP_BATTERY_OK, &prior));
    puts("PASS: BAT V1 protocol, checksums, stale sample suppression, buffer sizes, uint32 bounds");
}
