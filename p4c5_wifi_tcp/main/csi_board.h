#pragma once

#include "driver/i2c_master.h"

// On success the caller owns the bus and can attach the OV2710 SCCB device.
// A missing expander or mux returns ESP_ERR_NOT_FOUND. Failure releases the bus.
esp_err_t csi_board_init(i2c_master_bus_handle_t *bus);
