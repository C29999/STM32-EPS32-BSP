#pragma once

#include "bsp_battery.h"
#include <stddef.h>

/* Includes space for CR LF and NUL. The return length excludes NUL. */
#define BATTERY_LINE_SIZE 72U
size_t battery_report(char *line, size_t capacity, uint32_t seq, uint32_t ms,
                      bsp_battery_status_t status, const bsp_battery_sample_t *sample);
