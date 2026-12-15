#include <string.h>
#include "bsp_can.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_twai.h"
#include "esp_twai_onchip.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

/* Fabrication netlist: U8.29 -> U17.D, U8.30 <- U17.R. */
#define CAN_TX_GPIO GPIO_NUM_20
#define CAN_RX_GPIO GPIO_NUM_21
#define TX_DEADLINE_MS 100U

static twai_node_handle_t node;
static can_link_t link_state;
static QueueHandle_t rx_frames;
static QueueHandle_t app_messages;
static twai_frame_t tx;
static uint8_t tx_data[8];
static bool tx_pending;
static bool recovering;
static uint32_t tx_started_ms;

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static bool IRAM_ATTR receive_isr(twai_node_handle_t handle,
                                 const twai_rx_done_event_data_t *event, void *context)
{
    can_protocol_frame_t frame = {0};
    twai_frame_t rx = {.buffer = frame.data, .buffer_len = sizeof(frame.data)};
    if (twai_node_receive_from_isr(handle, &rx) != ESP_OK ||
        rx.header.ide || rx.header.rtr || rx.header.fdf || rx.header.dlc > sizeof(frame.data)) {
        return false;
    }
    frame.id = rx.header.id;
    frame.dlc = rx.header.dlc;
    BaseType_t wake = pdFALSE;
    xQueueSendFromISR(rx_frames, &frame, &wake);
    return wake == pdTRUE;
}

static esp_err_t open_node(void)
{
    const twai_onchip_node_config_t config = {
        .io_cfg = {.tx = CAN_TX_GPIO, .rx = CAN_RX_GPIO, .quanta_clk_out = -1, .bus_off_indicator = -1},
        .bit_timing.bitrate = CAN_PROTOCOL_BITRATE,
        .fail_retry_cnt = 0,
        .tx_queue_depth = 1,
        .flags.no_receive_rtr = 1,
    };
    const twai_event_callbacks_t callbacks = {.on_rx_done = receive_isr};
    esp_err_t err = twai_new_node_onchip(&config, &node);
    if (err != ESP_OK) {
        return err;
    }
    err = twai_node_register_event_callbacks(node, &callbacks, NULL);
    if (err == ESP_OK) {
        err = twai_node_enable(node);
    }
    if (err != ESP_OK) {
        twai_node_delete(node);
        node = NULL;
    }
    return err;
}

static bool submit_frame(void *context, const can_protocol_frame_t *frame)
{
    /* One persistent buffer. Never enqueue behind a frame still owned by TWAI. */
    if (!node || recovering || twai_node_transmit_wait_all_done(node, 0) != ESP_OK) {
        return false;
    }
    memcpy(tx_data, frame->data, frame->dlc);
    tx = (twai_frame_t){.header.id = frame->id, .buffer = tx_data, .buffer_len = frame->dlc};
    tx_pending = twai_node_transmit(node, &tx, 0) == ESP_OK;
    tx_started_ms = now_ms();
    return tx_pending;
}

static void deliver_data(void *context, const can_message_t *message)
{
    xQueueSend(app_messages, message, 0);
}

esp_err_t bsp_can_init(void)
{
    if (rx_frames) {
        return ESP_ERR_INVALID_STATE;
    }
    rx_frames = xQueueCreate(32, sizeof(can_protocol_frame_t));
    app_messages = xQueueCreate(16, sizeof(can_message_t));
    esp_err_t err = ESP_ERR_NO_MEM;
    if (rx_frames && app_messages) {
        can_link_init(&link_state, CAN_NODE_ESP32, now_ms(), submit_frame, deliver_data, NULL);
        err = open_node();
    }
    if (err != ESP_OK) {
        if (app_messages) {
            vQueueDelete(app_messages);
            app_messages = NULL;
        }
        if (rx_frames) {
            vQueueDelete(rx_frames);
            rx_frames = NULL;
        }
    }
    return err;
}

esp_err_t bsp_can_service(void)
{
    if (!rx_frames) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!node) {
        return open_node();
    }
    can_protocol_frame_t frame;
    bool received = xQueueReceive(rx_frames, &frame, 1) == pdTRUE;
    uint32_t now = now_ms();
    twai_node_status_t status;
    esp_err_t err = twai_node_get_info(node, &status, NULL);
    if (err != ESP_OK) {
        return err;
    }
    if (status.state == TWAI_ERROR_BUS_OFF) {
        if (!recovering) {
            err = twai_node_recover(node);
            recovering = err == ESP_OK;
            ESP_LOGW("bsp_can", "Bus-off, recovery: %s", esp_err_to_name(err));
        }
    } else {
        recovering = false;
        if (tx_pending && twai_node_transmit_wait_all_done(node, 0) == ESP_OK) {
            tx_pending = false;
        }
        if (tx_pending && now - tx_started_ms >= TX_DEADLINE_MS) {
            /* A continuously busy bus can prevent even a single-shot frame
             * from winning arbitration. Discard the old controller transaction. */
            err = twai_node_disable(node);
            if (err != ESP_OK) {
                return err;
            }
            err = twai_node_delete(node);
            if (err != ESP_OK) {
                return err;
            }
            node = NULL;
            tx_pending = false;
            ESP_LOGW("bsp_can", "TX deadline expired, reopening controller");
            return open_node();
        }
    }
    bool f407_was_online = link_state.peers[CAN_NODE_F407].online;
    if (received) {
        can_link_on_frame(&link_state, &frame, now);
    }
    can_link_poll(&link_state, now, 0);
    bool f407_online = link_state.peers[CAN_NODE_F407].online;
    if (f407_online != f407_was_online) {
        ESP_LOGI("bsp_can", "F407 %s", f407_online ? "online" : "offline");
    }
    return err;
}

can_link_result_t bsp_can_send_data(uint8_t destination, const uint8_t *data, uint8_t length)
{
    if (!node) {
        return CAN_LINK_TX_REJECTED;
    }
    return can_link_send_data(&link_state, destination, data, length);
}

bool bsp_can_receive_data(can_message_t *message)
{
    return message && app_messages && xQueueReceive(app_messages, message, 0) == pdTRUE;
}
