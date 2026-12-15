#include "bsp.h"
#include "bsp_can.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

void app_main(void)
{
    bsp_log_boot_info();
    esp_err_t err;
    while ((err = bsp_can_init()) != ESP_OK) {
        ESP_LOGE("app", "CAN initialization failed: %s", esp_err_to_name(err));
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    ESP_LOGI("app", "CAN node 2 ready, 500 kbit/s, TX GPIO20, RX GPIO21");
    for (;;) {
        err = bsp_can_service();
        if (err != ESP_OK) {
            ESP_LOGW("app", "CAN service: %s", esp_err_to_name(err));
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        can_message_t message;
        if (bsp_can_receive_data(&message)) {
            ESP_LOGI("app", "DATA from node %u, seq %u, %u bytes",
                     message.source, message.sequence, message.length);
            ESP_LOG_BUFFER_HEXDUMP("app", message.payload, message.length, ESP_LOG_INFO);
        }
    }
}
