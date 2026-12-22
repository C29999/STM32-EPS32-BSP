/* OV2710 RAW10 -> P4 ISP RGB565 -> hardware JPEG. Only the CSI task
 * owns the sensor, controller and encoder. The TCP task requests a mode. */
#include "csi_camera.h"
#include "camera_server.h"
#include "csi_board.h"
#include "ov2710.h"

#include <stdatomic.h>
#include <stdlib.h>
#include "driver/isp.h"
#include "driver/jpeg_encode.h"
#include "esp_cam_ctlr.h"
#include "esp_cam_ctlr_csi.h"
#include "esp_check.h"
#include "esp_ldo_regulator.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#define RGB_SIZE (OV2710_WIDTH * OV2710_HEIGHT * 2U)
#define RGB_BUFFERS 2

static const char *TAG = "ov2710_csi";
static TaskHandle_t worker;
static atomic_uint requested_width = CAMERA_IDLE;

typedef struct {
    esp_ldo_channel_handle_t phy;
    esp_cam_ctlr_handle_t controller;
    isp_proc_handle_t isp;
    jpeg_encoder_handle_t encoder;
    uint8_t *rgb[RGB_BUFFERS];
    uint8_t *jpeg;
    QueueHandle_t ready;
    atomic_bool available[RGB_BUFFERS];
} pipeline_t;

static pipeline_t pipeline;

void csi_camera_set_width(unsigned width)
{
    atomic_store(&requested_width, width);
    xTaskNotifyGive(worker);
}

// The driver falls back to its own buffer if both frames are still in use.
// The callback also runs from task context during esp_cam_ctlr_start().
static bool IRAM_ATTR next_frame(esp_cam_ctlr_handle_t ctlr, esp_cam_ctlr_trans_t *trans, void *ctx)
{
    pipeline_t *p = ctx;
    for (unsigned i = 0; i < RGB_BUFFERS; ++i) {
        if (atomic_exchange(&p->available[i], false)) {
            trans->buffer = p->rgb[i];
            trans->buflen = RGB_SIZE;
            break;
        }
    }
    return false;
}

static bool IRAM_ATTR frame_ready(esp_cam_ctlr_handle_t ctlr, esp_cam_ctlr_trans_t *trans, void *ctx)
{
    pipeline_t *p = ctx;
    BaseType_t wake = pdFALSE;
    for (unsigned i = 0; i < RGB_BUFFERS; ++i) {
        if (trans->buffer == p->rgb[i]) {
            if (trans->received_size != RGB_SIZE || xQueueSendFromISR(p->ready, &i, &wake) != pdPASS) {
                atomic_store(&p->available[i], true);
            }
            break;
        }
    }
    return wake == pdTRUE;
}

static esp_err_t prepare_pipeline(pipeline_t *p)
{
    const esp_ldo_channel_config_t phy = {.chan_id = 3, .voltage_mv = 2500};
    ESP_RETURN_ON_ERROR(esp_ldo_acquire_channel(&phy, &p->phy), TAG, "MIPI PHY LDO");
    const esp_cam_ctlr_csi_config_t csi = {
        .ctlr_id = 0, .h_res = OV2710_WIDTH, .v_res = OV2710_HEIGHT,
        .data_lane_num = OV2710_LANES, .lane_bit_rate_mbps = OV2710_LANE_MBPS,
        .input_data_color_type = CAM_CTLR_COLOR_RAW10,
        .output_data_color_type = CAM_CTLR_COLOR_RGB565,
        .queue_items = 1,
    };
    ESP_RETURN_ON_ERROR(esp_cam_new_csi_ctlr(&csi, &p->controller), TAG, "CSI controller");
    const esp_cam_ctlr_evt_cbs_t callbacks = {
        .on_get_new_trans = next_frame,
        .on_trans_finished = frame_ready,
    };
    ESP_RETURN_ON_ERROR(esp_cam_ctlr_register_event_callbacks(p->controller, &callbacks, p),
                        TAG, "CSI callbacks");
    const esp_isp_processor_cfg_t isp = {
        .clk_src = ISP_CLK_SRC_PLL160,
        .clk_hz = 160000000,
        .input_data_source = ISP_INPUT_DATA_SOURCE_CSI,
        .input_data_color_type = ISP_COLOR_RAW10,
        .output_data_color_type = ISP_COLOR_RGB565,
        .bayer_order = COLOR_RAW_ELEMENT_ORDER_BGGR,
        .h_res = OV2710_WIDTH, .v_res = OV2710_HEIGHT,
    };
    ESP_RETURN_ON_ERROR(esp_isp_new_processor(&isp, &p->isp), TAG, "ISP");
    const jpeg_encode_engine_cfg_t engine = {.timeout_ms = 500};
    ESP_RETURN_ON_ERROR(jpeg_new_encoder_engine(&engine, &p->encoder), TAG, "JPEG engine");
    size_t allocated;
    const jpeg_encode_memory_alloc_cfg_t input = {.buffer_direction = JPEG_ENC_ALLOC_INPUT_BUFFER};
    const jpeg_encode_memory_alloc_cfg_t output = {.buffer_direction = JPEG_ENC_ALLOC_OUTPUT_BUFFER};
    for (unsigned i = 0; i < RGB_BUFFERS; ++i) {
        p->rgb[i] = jpeg_alloc_encoder_mem(RGB_SIZE, &input, &allocated);
        if (!p->rgb[i]) {
            return ESP_ERR_NO_MEM;
        }
    }
    p->jpeg = jpeg_alloc_encoder_mem(JPEG_LIMIT, &output, &allocated);
    p->ready = xQueueCreate(RGB_BUFFERS, sizeof(unsigned));
    if (!p->jpeg || !p->ready) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

static void release_pipeline(pipeline_t *p)
{
    if (p->controller) {
        esp_cam_ctlr_del(p->controller);
    }
    if (p->isp) {
        esp_isp_del_processor(p->isp);
    }
    if (p->phy) {
        esp_ldo_release_channel(p->phy);
    }
    if (p->encoder) {
        jpeg_del_encoder_engine(p->encoder);
    }
    if (p->ready) {
        vQueueDelete(p->ready);
    }
    for (unsigned i = 0; i < RGB_BUFFERS; ++i) {
        free(p->rgb[i]);
    }
    free(p->jpeg);
    *p = (pipeline_t){0};
}

static esp_err_t capture_frames(pipeline_t *p, unsigned width)
{
    const jpeg_encode_cfg_t config = {
        .width = OV2710_WIDTH, .height = OV2710_HEIGHT,
        .src_type = JPEG_ENCODE_IN_FORMAT_RGB565,
        .sub_sample = JPEG_DOWN_SAMPLING_YUV420, .image_quality = 65,
    };
    bool first = true;
    unsigned timeouts = 0;
    while (atomic_load(&requested_width) == width) {
        unsigned index;
        if (xQueueReceive(p->ready, &index, pdMS_TO_TICKS(100)) != pdTRUE) {
            if (++timeouts >= 20) {
                ESP_LOGW(TAG, "No CSI frame for 2 s, check MCLK and D0");
                return ESP_ERR_TIMEOUT;
            }
            continue;
        }
        timeouts = 0;
        uint32_t size = 0;
        esp_err_t err = jpeg_encoder_process(p->encoder, &config, p->rgb[index], RGB_SIZE,
                                             p->jpeg, JPEG_LIMIT, &size);
        atomic_store(&p->available[index], true);
        ESP_RETURN_ON_ERROR(err, TAG, "JPEG encode");
        if (size < 4 || size > JPEG_LIMIT || p->jpeg[0] != 0xff || p->jpeg[1] != 0xd8 ||
            p->jpeg[size - 2] != 0xff || p->jpeg[size - 1] != 0xd9) {
            return ESP_ERR_INVALID_RESPONSE;
        }
        if (first) {
            ESP_LOGI(TAG, "MJPEG %ux%u, first frame %u bytes", OV2710_WIDTH, OV2710_HEIGHT, (unsigned)size);
            first = false;
        }
        camera_publish(&csi_feed, p->jpeg, size, width);
    }
    return ESP_OK;
}

static esp_err_t stream_camera(pipeline_t *p, unsigned width)
{
    esp_err_t ret = ESP_OK;
    xQueueReset(p->ready);
    for (unsigned i = 0; i < RGB_BUFFERS; ++i) {
        atomic_store(&p->available[i], true);
    }
    ESP_RETURN_ON_ERROR(esp_cam_ctlr_enable(p->controller), TAG, "CSI enable");
    ESP_GOTO_ON_ERROR(esp_isp_enable(p->isp), disable_csi, TAG, "ISP enable");
    ESP_GOTO_ON_ERROR(esp_cam_ctlr_start(p->controller), disable_isp, TAG, "CSI start");
    ret = ov2710_stream(true);
    if (ret == ESP_OK) {
        ret = capture_frames(p, width);
    }
    ESP_ERROR_CHECK_WITHOUT_ABORT(ov2710_stream(false));
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_cam_ctlr_stop(p->controller));
disable_isp:
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_isp_disable(p->isp));
disable_csi:
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_cam_ctlr_disable(p->controller));
    return ret;
}

static void csi_task(void *arg)
{
    i2c_master_bus_handle_t bus = NULL;
    esp_err_t err = csi_board_init(&bus);
    if (err == ESP_OK) {
        err = ov2710_init(bus);
        if (err != ESP_OK) {
            i2c_del_master_bus(bus);
        }
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "CSI unavailable at boot: %s", esp_err_to_name(err));
        // The listener stays up. Re-probe after powering down to fit the FPC.
        camera_start_failed(&csi_feed, err == ESP_ERR_NOT_FOUND ? "not_found" : "error");
        vTaskDelete(NULL);
        return;
    }
    camera_presence(&csi_feed, true);
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        unsigned width = atomic_load(&requested_width);
        if (width == CAMERA_IDLE) {
            continue;
        }
        if (width && width != OV2710_WIDTH) {
            camera_capture_error(&csi_feed, width, "unsupported");
            continue;
        }
        if (!pipeline.controller) {
            err = prepare_pipeline(&pipeline);
            if (err != ESP_OK) {
                release_pipeline(&pipeline);
                camera_capture_error(&csi_feed, width, err == ESP_ERR_NO_MEM ? "no_memory" : "error");
                continue;
            }
        }
        err = stream_camera(&pipeline, width);
        if (err != ESP_OK) {
            camera_capture_error(&csi_feed, width, err == ESP_ERR_TIMEOUT ? "stale" : "error");
        }
    }
}

bool csi_camera_start(void)
{
    return xTaskCreatePinnedToCore(csi_task, "ov2710", 6144, NULL, 7, &worker,
                                   portNUM_PROCESSORS - 1) == pdPASS;
}
