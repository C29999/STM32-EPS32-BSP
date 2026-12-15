#include <inttypes.h>
#include "bsp.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_log.h"
#include "esp_system.h"
#include "sdkconfig.h"

static const char *TAG = "bsp";

void bsp_log_boot_info(void)
{
    esp_chip_info_t chip;
    esp_chip_info(&chip);
    ESP_LOGI(TAG, "%s rev %u.%u, %u cores, reset reason %d",
             CONFIG_IDF_TARGET, (unsigned)(chip.revision / 100),
             (unsigned)(chip.revision % 100), (unsigned)chip.cores,
             (int)esp_reset_reason());

    uint32_t flash_bytes;
    esp_err_t err = esp_flash_get_physical_size(NULL, &flash_bytes);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Detected flash: %" PRIu32 " bytes, image setting: %s",
                 flash_bytes, CONFIG_ESPTOOLPY_FLASHSIZE);
    } else {
        ESP_LOGW(TAG, "Flash size probe failed: %s", esp_err_to_name(err));
    }
    ESP_LOGI(TAG, "Minimum free heap: %" PRIu32 " bytes", esp_get_minimum_free_heap_size());
}
