#include "csi_board.h"

#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define EXPANDER_ADDR   0x20  // U802 TCA9534, A2:A0 grounded
#define MUX_ADDR        0x70  // U803 TCA9543A, A1:A0 grounded
#define EXP_OUTPUT      0x01
#define EXP_CONFIG      0x03
#define RESET_GATE      (1U << 0)  // Q880 inverts P0 onto OV2710_RESET_N
#define IO_ENABLE       (1U << 1)  // P1 enables U882
#define CSI_CHANNEL     0x01
#define I2C_TIMEOUT_MS  50

static const char *TAG = "csi_board";

static esp_err_t attach(i2c_master_bus_handle_t bus, uint8_t address, i2c_master_dev_handle_t *device)
{
    esp_err_t err = i2c_master_probe(bus, address, I2C_TIMEOUT_MS);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "%s at 0x%02x: %s", address == EXPANDER_ADDR ? "U802" : "U803",
                 address, esp_err_to_name(err));
        return err;
    }
    const i2c_device_config_t config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = address,
        .scl_speed_hz = 100000,
    };
    return i2c_master_bus_add_device(bus, &config, device);
}

static esp_err_t set_register(i2c_master_dev_handle_t expander, uint8_t reg, uint8_t value)
{
    const uint8_t data[] = {reg, value};
    return i2c_master_transmit(expander, data, sizeof(data), I2C_TIMEOUT_MS);
}

static esp_err_t enable_csi(i2c_master_dev_handle_t expander, i2c_master_dev_handle_t mux)
{
    uint8_t output, direction;
    const uint8_t output_reg = EXP_OUTPUT;
    const uint8_t config_reg = EXP_CONFIG;
    const uint8_t channel = CSI_CHANNEL;
    ESP_RETURN_ON_ERROR(i2c_master_transmit_receive(expander, &output_reg, 1, &output, 1, I2C_TIMEOUT_MS),
                        TAG, "Read U802 output");
    ESP_RETURN_ON_ERROR(i2c_master_transmit_receive(expander, &config_reg, 1, &direction, 1, I2C_TIMEOUT_MS),
                        TAG, "Read U802 direction");

    // Preload P0/P1 before switching them to outputs. Preserve P2 through P7.
    output &= ~(RESET_GATE | IO_ENABLE);
    direction &= ~(RESET_GATE | IO_ENABLE);
    ESP_RETURN_ON_ERROR(set_register(expander, EXP_OUTPUT, output | RESET_GATE), TAG, "Assert reset");
    ESP_RETURN_ON_ERROR(set_register(expander, EXP_CONFIG, direction), TAG, "Configure U802");
    ESP_RETURN_ON_ERROR(i2c_master_transmit(mux, &channel, 1, I2C_TIMEOUT_MS), TAG, "Select CSI on U803");

    // Y880 supplies the 24 MHz clock. Allow the sensor and its reset RC to settle.
    vTaskDelay(pdMS_TO_TICKS(10));
    ESP_RETURN_ON_ERROR(set_register(expander, EXP_OUTPUT, output | RESET_GATE | IO_ENABLE),
                        TAG, "Enable U882");
    ESP_RETURN_ON_ERROR(set_register(expander, EXP_OUTPUT, output | IO_ENABLE), TAG, "Release reset");
    vTaskDelay(pdMS_TO_TICKS(20));
    return ESP_OK;
}

esp_err_t csi_board_init(i2c_master_bus_handle_t *bus)
{
    if (!bus) {
        return ESP_ERR_INVALID_ARG;
    }
    *bus = NULL;
    const i2c_master_bus_config_t config = {
        .i2c_port = -1,
        .sda_io_num = GPIO_NUM_22,
        .scl_io_num = GPIO_NUM_23,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true, // Keep pins idle even without R821/R822 fitted.
    };
    i2c_master_bus_handle_t master = NULL;
    i2c_master_dev_handle_t expander = NULL, mux = NULL;
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&config, &master), TAG, "Create camera I2C bus");
    esp_err_t err = attach(master, EXPANDER_ADDR, &expander);
    if (err == ESP_OK) {
        err = attach(master, MUX_ADDR, &mux);
    }
    if (err == ESP_OK) {
        err = enable_csi(expander, mux);
    }
    if (mux) {
        i2c_master_bus_rm_device(mux);
    }
    if (expander) {
        i2c_master_bus_rm_device(expander);
    }
    if (err != ESP_OK) {
        i2c_del_master_bus(master);
        return err;
    }
    *bus = master;
    return ESP_OK;
}
