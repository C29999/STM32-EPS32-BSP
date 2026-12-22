/*
 * SPDX-FileCopyrightText: 2024-2025 Espressif Systems (Shanghai) CO LTD
 * SPDX-License-Identifier: Apache-2.0
 *
 * Adapted from esp_cam_sensor/sensors/ov2710 (ov2710.c and
 * private_include/ov2710_mipi_1lane_24Minput_1280x720_raw10_25fps.h):
 * https://github.com/espressif/esp-video-components/tree/b539ccf5fa5e2add99dc13c5ae30372b4c502172/esp_cam_sensor/sensors/ov2710
 * Single-mode implementation with native ESP-IDF master I2C transactions.
 */
#include "ov2710.h"

#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define SENSOR_ADDRESS 0x36
#define I2C_TIMEOUT_MS 50
#define DELAY_MS 0xffff

static const char *TAG = "ov2710";
static i2c_master_dev_handle_t sensor;

typedef struct {
    uint16_t address;
    uint8_t value;
} register_setting_t;

static const register_setting_t mode_720p[] = {
    // Reset, stop the MIPI clock in LP-11 and enter standby.
    {0x3103, 0x93},
    {0x3008, 0x82},
    {DELAY_MS, 0x04},
    {0x4800, 0x01},
    {0x3008, 0x42},
    {DELAY_MS, 0x04},

    // Analog setup and sensor timing.
    {0x3103, 0x93},
    {0x3017, 0x00},
    {0x3018, 0x00},
    {0x3706, 0x61},
    {0x3712, 0x0c},
    {0x3630, 0x6d},
    {0x3801, 0xb4},
    {0x3621, 0x04},
    {0x3604, 0x60},
    {0x3603, 0xa7},
    {0x3631, 0x26},
    {0x3600, 0x04},
    {0x3620, 0x37},
    {0x3623, 0x00},
    {0x3702, 0x9e},
    {0x3703, 0x5c},
    {0x3704, 0x40},
    {0x370d, 0x0f},
    {0x3713, 0x9f},
    {0x3714, 0x4c},
    {0x3710, 0x9e},
    {0x3801, 0xc4},
    {0x3605, 0x05},
    {0x3606, 0x3f},
    {0x302d, 0x90},
    {0x370b, 0x40},
    {0x3716, 0x31},
    {0x3707, 0x52},
    {0x380d, 0x74},
    {0x5181, 0x20},
    {0x518f, 0x00},
    {0x4301, 0xff},
    {0x4303, 0x00},
    {0x3a00, 0x78},
    {0x300f, 0x88},
    {0x3011, 0x28},
    {0x3a1a, 0x06},
    {0x3a18, 0x00},
    {0x3a19, 0x7a},
    {0x3a13, 0x54},
    {0x382e, 0x0f},
    {0x381a, 0x1a},
    {0x401d, 0x02},
    {0x381c, 0x10},
    {0x381d, 0xb8},
    {0x381e, 0x02},
    {0x381f, 0xdc},
    {0x3820, 0x0a},
    {0x3821, 0x29},

    // Sensor window and output size.
    {0x3804, 0x05},
    {0x3805, 0x00},
    {0x3806, 0x02},
    {0x3807, 0xd0},
    {0x3808, 0x05},
    {0x3809, 0x00},
    {0x380a, 0x02},
    {0x380b, 0xd0},
    {0x380c, 0x09},
    {0x380d, 0x74},
    {0x380e, 0x05},
    {0x380f, 0x2a},
    {0x5688, 0x03},
    {0x5684, 0x05},
    {0x5685, 0x00},
    {0x5686, 0x02},
    {0x5687, 0xd0},

    // Flicker control and MIPI PLL.
    {0x3a08, 0x1b},
    {0x3a09, 0xe6},
    {0x3a0a, 0x17},
    {0x3a0b, 0x40},
    {0x3a0e, 0x01},
    {0x3a0d, 0x02},
    {0x3011, 0x0a},
    {0x300f, 0xc3},
    {0x300e, 0x04},
    {0x4801, 0x0f},
    {0x4800, 0x24},

    // Automatic exposure thresholds for the driver's default target 0x30.
    {0x3a0f, 0x33},
    {0x3a10, 0x2c},
    {0x3a1b, 0x34},
    {0x3a1e, 0x2b},
    {0x3a11, 0x66},
    {0x3a1f, 0x16},
};

static esp_err_t write_reg(uint16_t address, uint8_t value)
{
    const uint8_t data[] = {address >> 8, address & 0xff, value};
    return i2c_master_transmit(sensor, data, sizeof(data), I2C_TIMEOUT_MS);
}

static esp_err_t read_reg(uint16_t address, uint8_t *value)
{
    const uint8_t data[] = {address >> 8, address & 0xff};
    return i2c_master_transmit_receive(sensor, data, sizeof(data), value, 1, I2C_TIMEOUT_MS);
}

esp_err_t ov2710_stream(bool on)
{
    if (!sensor) {
        return ESP_ERR_INVALID_STATE;
    }
    if (on) {
        ESP_RETURN_ON_ERROR(write_reg(0x4201, 0x00), TAG, "Prepare output");
        ESP_RETURN_ON_ERROR(write_reg(0x4202, 0x00), TAG, "Enable output");
        return write_reg(0x3008, 0x02);
    }
    ESP_RETURN_ON_ERROR(write_reg(0x3008, 0x42), TAG, "Enter standby");
    ESP_RETURN_ON_ERROR(write_reg(0x4201, 0x00), TAG, "Prepare output");
    return write_reg(0x4202, 0x0f);
}

static esp_err_t configure(void)
{
    uint8_t high, low;
    ESP_RETURN_ON_ERROR(read_reg(0x300a, &high), TAG, "Read PID high byte");
    ESP_RETURN_ON_ERROR(read_reg(0x300b, &low), TAG, "Read PID low byte");
    const unsigned pid = (high << 8) | low;
    if (pid != 0x2710) {
        ESP_LOGE(TAG, "Expected 0x2710, received 0x%04x", pid);
        return ESP_ERR_NOT_FOUND;
    }
    ESP_LOGI(TAG, "PID 0x%04x, configuring %dx%d RAW10 at 25 fps", pid, OV2710_WIDTH, OV2710_HEIGHT);
    for (size_t i = 0; i < sizeof(mode_720p) / sizeof(mode_720p[0]); ++i) {
        const register_setting_t *reg = &mode_720p[i];
        if (reg->address == DELAY_MS) {
            vTaskDelay(pdMS_TO_TICKS(reg->value) + 1);
        } else {
            ESP_RETURN_ON_ERROR(write_reg(reg->address, reg->value), TAG, "Write register 0x%04x", reg->address);
        }
    }
    return ov2710_stream(false);
}

esp_err_t ov2710_init(i2c_master_bus_handle_t bus)
{
    if (!bus) {
        return ESP_ERR_INVALID_ARG;
    }
    if (sensor) {
        return ESP_ERR_INVALID_STATE;
    }
    const i2c_device_config_t config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = SENSOR_ADDRESS,
        .scl_speed_hz = 100000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_probe(bus, SENSOR_ADDRESS, I2C_TIMEOUT_MS), TAG, "No ACK at 0x36");
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bus, &config, &sensor), TAG, "Attach sensor");
    esp_err_t err = configure();
    if (err != ESP_OK) {
        i2c_master_bus_rm_device(sensor);
        sensor = NULL;
    }
    return err;
}
