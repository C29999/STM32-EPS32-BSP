#pragma once

#include <stdbool.h>

#include "driver/i2c_master.h"
#include "esp_err.h"

// 24 MHz XCLK, RAW10 BGGR at 25 fps. Only CSI D0 is active.
#define OV2710_WIDTH 1280
#define OV2710_HEIGHT 720
#define OV2710_LANES 1
#define OV2710_LANE_MBPS 800

// The camera task owns these calls and selects the CSI I2C channel first.
// Initialization validates the sensor and leaves its output in standby.
esp_err_t ov2710_init(i2c_master_bus_handle_t bus);
esp_err_t ov2710_stream(bool on);
