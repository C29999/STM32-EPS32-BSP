#include "uvc_camera.h"
#include "camera_server.h"

#include <limits.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_intr_alloc.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "usb/usb_host.h"
#include "usb/uvc_host.h"

#define STREAM_TIMEOUT pdMS_TO_TICKS(4000)

static const char *TAG = "uvc_cam";
static QueueHandle_t arrivals;
static QueueHandle_t frames;
static atomic_uint requested_width = CAMERA_IDLE;
static atomic_uint request_generation;
static unsigned active_generation;
static atomic_bool detached;
static atomic_uint transfer_errors;

void uvc_camera_set_width(unsigned width)
{
    atomic_store(&requested_width, width);
    atomic_fetch_add(&request_generation, 1);
}

static void usb_events(void *arg)
{
    for (;;) {
        uint32_t flags = 0;
        if (usb_host_lib_handle_events(portMAX_DELAY, &flags) != ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        if (flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) {
            usb_host_device_free_all();
        }
    }
}

static void on_camera(const uvc_host_driver_event_data_t *event, void *ctx)
{
    if (event->type == UVC_HOST_DRIVER_EVENT_DEVICE_CONNECTED &&
        event->device_connected.uvc_stream_index == 0) {
        xQueueOverwrite(arrivals, &event->device_connected.dev_addr);
    }
}

static void on_stream_event(const uvc_host_stream_event_data_t *event, void *ctx)
{
    if (event->type == UVC_HOST_DEVICE_DISCONNECTED) {
        atomic_store(&detached, true);
    } else if (event->type == UVC_HOST_TRANSFER_ERROR ||
               event->type == UVC_HOST_FRAME_BUFFER_OVERFLOW ||
               event->type == UVC_HOST_FRAME_BUFFER_UNDERFLOW) {
        atomic_fetch_add(&transfer_errors, 1);
    }
}

static bool on_frame(const uvc_host_frame_t *frame, void *ctx)
{
    // A full queue means the consumer is still copying. Drop rather than block USB.
    return xQueueSend(frames, &frame, 0) != pdPASS;
}

static bool still_attached(void)
{
    return !atomic_load(&detached) && !uxQueueMessagesWaiting(arrivals);
}

static bool requested(unsigned width)
{
    return still_attached() && width == atomic_load(&requested_width)
           && active_generation == atomic_load(&request_generation);
}

static bool capture(uvc_host_stream_hdl_t stream, unsigned width)
{
    TickType_t last = xTaskGetTickCount();
    bool started = false;
    while (requested(width)) {
        uvc_host_frame_t *frame;
        if (xQueueReceive(frames, &frame, pdMS_TO_TICKS(100)) == pdPASS) {
            const uint8_t *jpeg = frame->data;
            size_t len = frame->data_len;
            // Some webcams pad the final transfer after the JPEG end marker.
            if (len <= JPEG_LIMIT && len >= 4 && jpeg[0] == 0xff && jpeg[1] == 0xd8) {
                while (len >= 4 && !(jpeg[len-2] == 0xff && jpeg[len-1] == 0xd9)) {
                    --len;
                }
                if (len >= 4 && requested(width)) {
                    if (!started) {
                        ESP_LOGI(TAG, "MJPEG %ux%u, first frame %u bytes",
                                 frame->vs_format.h_res, frame->vs_format.v_res, (unsigned)len);
                        started = true;
                    }
                    camera_publish(&usb_feed, jpeg, len, width);
                    last = xTaskGetTickCount();
                }
            }
            uvc_host_frame_return(stream, frame);
        }
        if (xTaskGetTickCount() - last >= STREAM_TIMEOUT) {
            ESP_LOGW(TAG, "No complete JPEG for 4 s, %u USB/buffer errors",
                     atomic_load(&transfer_errors));
            return false;
        }
    }
    return true;
}

static bool try_mode(uint8_t addr, unsigned width, const uvc_host_frame_info_t *mode)
{
    const uvc_host_stream_config_t config = {
        .event_cb = on_stream_event,
        .frame_cb = on_frame,
        .usb.dev_addr = addr,
        .vs_format = {
            .format = UVC_VS_FORMAT_MJPEG,
            .h_res = mode->h_res,
            .v_res = mode->v_res,
            .fps = 0, // Use the camera's advertised default for this mode.
        },
        .advanced = {
            .number_of_frame_buffers = 3,
            .frame_size = JPEG_LIMIT,
            .frame_heap_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,
            .number_of_urbs = 4,
            .urb_size = 10 * 1024,
        },
    };
    ESP_LOGI(TAG, "Requesting MJPEG %ux%u", mode->h_res, mode->v_res);
    atomic_store(&transfer_errors, 0);
    uvc_host_stream_hdl_t stream = NULL;
    esp_err_t err = uvc_host_stream_open(&config, pdMS_TO_TICKS(800), &stream);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Open failed: %s", esp_err_to_name(err));
        return false;
    }
    bool done = false;
    err = uvc_host_stream_start(stream);
    if (err == ESP_OK) {
        done = capture(stream, width);
        // The driver has already paused the stream upon disconnection.
        if (!atomic_load(&detached)) {
            uvc_host_stream_stop(stream);
        }
    } else {
        ESP_LOGW(TAG, "Start failed: %s", esp_err_to_name(err));
    }
    uvc_host_frame_t *frame;
    while (xQueueReceive(frames, &frame, 0) == pdPASS) {
        uvc_host_frame_return(stream, frame);
    }
    ESP_ERROR_CHECK_WITHOUT_ABORT(uvc_host_stream_close(stream));
    return done;
}

static unsigned score(const uvc_host_frame_info_t *mode, unsigned width)
{
    unsigned w = mode->h_res;
    unsigned h = mode->v_res;
    if (mode->format != UVC_VS_FORMAT_MJPEG || !w || !h || w > 1920 || h > 1080) {
        return UINT_MAX;
    }
    if (width) {
        unsigned height = width == 640 ? 480 : width == 1280 ? 720 : 1080;
        return w == width && h == height ? 0 : UINT_MAX;
    }
    return abs((int)w - 640) + abs((int)h - 480);
}

static void run_camera(uint8_t addr, unsigned width)
{
    size_t count = 0;
    if (uvc_host_get_frame_list(addr, 0, NULL, &count) != ESP_OK || !count || count > 128) {
        camera_capture_error(&usb_feed, width, "unsupported");
        return;
    }
    uvc_host_frame_info_t *modes = calloc(count, sizeof(*modes));
    if (!modes || uvc_host_get_frame_list(addr, 0, (uvc_host_frame_info_t (*)[])modes, &count) != ESP_OK) {
        free(modes);
        camera_capture_error(&usb_feed, width, "error");
        return;
    }
    for (size_t i = 0; i < count; i++) {
        ESP_LOGI(TAG, "USB %u: %s %ux%u", addr,
                 modes[i].format == UVC_VS_FORMAT_MJPEG ? "MJPEG" : "non-MJPEG",
                 modes[i].h_res, modes[i].v_res);
    }
    bool attempted = false;
    while (requested(width)) {
        uvc_host_frame_info_t *best = NULL;
        unsigned rank = UINT_MAX;
        for (size_t i = 0; i < count; i++) {
            unsigned value = score(&modes[i], width);
            if (value < rank) {
                best = &modes[i];
                rank = value;
            }
        }
        if (!best) {
            camera_capture_error(&usb_feed, width, attempted ? "error" : "unsupported");
            break;
        }
        attempted = true;
        if (try_mode(addr, width, best)) {
            break;
        }
        best->format = UVC_VS_FORMAT_DEFAULT;
    }
    free(modes);
}

static void camera_task(void *arg)
{
    uint8_t addr;
    for (;;) {
        xQueueReceive(arrivals, &addr, portMAX_DELAY);
        atomic_store(&detached, false);
        camera_presence(&usb_feed, true);
        while (still_attached()) {
            // A quick disconnect and reconnect can end with the same width.
            active_generation = atomic_load(&request_generation);
            unsigned width = atomic_load(&requested_width);
            if (width != CAMERA_IDLE) {
                run_camera(addr, width);
            }
            // Unsupported modes have no open handle to receive DEV_GONE.
            // Wait for a new request or hotplug instead of looping on a failed stream.
            while (requested(width)) {
                uint8_t addresses[8];
                int count = 0;
                if (usb_host_device_addr_list_fill(sizeof(addresses), addresses, &count) == ESP_OK &&
                    !memchr(addresses, addr, count)) {
                    atomic_store(&detached, true);
                    break;
                }
                vTaskDelay(pdMS_TO_TICKS(250));
            }
        }
        camera_presence(&usb_feed, false);
    }
}

bool uvc_camera_start(void)
{
    arrivals = xQueueCreate(1, sizeof(uint8_t));
    frames = xQueueCreate(1, sizeof(uvc_host_frame_t *));
    // P4 defaults to its high-speed PHY. Defer root port enumeration until
    // the UVC client is registered, including when a camera is plugged in at boot.
    const usb_host_config_t host = {
        .intr_flags = ESP_INTR_FLAG_LOWMED,
        .root_port_unpowered = true,
    };
    const uvc_host_driver_config_t driver = {
        .driver_task_stack_size = 5120,
        .driver_task_priority = 16,
        .xCoreID = 0,
        .create_background_task = true,
        .event_cb = on_camera,
    };
    if (!arrivals || !frames ||
        usb_host_install(&host) != ESP_OK ||
        xTaskCreate(usb_events, "usb_events", 4096, NULL, 15, NULL) != pdPASS ||
        uvc_host_install(&driver) != ESP_OK ||
        xTaskCreatePinnedToCore(camera_task, "uvc_camera", 6144, NULL, 8, NULL, 0) != pdPASS ||
        usb_host_lib_set_root_port_power(true) != ESP_OK) {
        ESP_LOGE(TAG, "Could not start USB host or camera task");
        return false;
    }
    return true;
}
