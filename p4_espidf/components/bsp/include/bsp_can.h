#pragma once

#include "can_link.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* All calls belong to one task. Call service continuously. It waits up to one
 * RTOS tick for RX and advances the link even when the bus is quiet. */
esp_err_t bsp_can_init(void);
esp_err_t bsp_can_service(void);
can_link_result_t bsp_can_send_data(uint8_t destination, const uint8_t *data, uint8_t length);
bool bsp_can_receive_data(can_message_t *message);

#ifdef __cplusplus
}
#endif
