/* Independent UVC and CSI listeners share the line-framed JPEG protocol. */
#include "camera_server.h"
#include "uvc_camera.h"
#include "csi_camera.h"
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"

#define VBUS_EN GPIO_NUM_3
#define USB_OC_N GPIO_NUM_2
#define FRAME_INTERVAL_US 33334
#define STATUS_INTERVAL_US 750000
#define STALE_US 2000000

struct camera_feed {
    const char *tag;
    uint16_t port;
    void (*set_width)(unsigned);
    SemaphoreHandle_t lock;
    uint8_t *latest;
    uint8_t *outgoing;
    size_t length;
    uint32_t sequence;
    int64_t frame_time;
    unsigned selection;
    const char *presence;
    const char *capture_error;
    const char *fault;
    const char *previous;
};

camera_feed_t usb_feed = {
    .tag = "uvc_preview", .port = UVC_PREVIEW_PORT, .set_width = uvc_camera_set_width,
};
camera_feed_t csi_feed = {
    .tag = "csi_preview", .port = CSI_PREVIEW_PORT, .set_width = csi_camera_set_width,
};

static const char *status_locked(camera_feed_t *feed)
{
    if (feed->fault) {
        return feed->fault;
    }
    return feed->capture_error ? feed->capture_error : feed->presence;
}

static void report_locked(camera_feed_t *feed, const char *status)
{
    if (!feed->previous || strcmp(feed->previous, status)) {
        ESP_LOGI(feed->tag, "camera %s", status);
        feed->previous = status;
    }
}

void camera_presence(camera_feed_t *feed, bool attached)
{
    xSemaphoreTake(feed->lock, portMAX_DELAY);
    feed->length = 0;
    feed->capture_error = NULL;
    feed->presence = attached ? "connected" : "disconnected";
    report_locked(feed, status_locked(feed));
    xSemaphoreGive(feed->lock);
}

void camera_start_failed(camera_feed_t *feed, const char *reason)
{
    xSemaphoreTake(feed->lock, portMAX_DELAY);
    feed->fault = reason;
    report_locked(feed, reason);
    xSemaphoreGive(feed->lock);
}

void camera_capture_error(camera_feed_t *feed, unsigned width, const char *error)
{
    xSemaphoreTake(feed->lock, portMAX_DELAY);
    if (width == feed->selection) {
        feed->length = 0;
        feed->capture_error = error;
        report_locked(feed, status_locked(feed));
    }
    xSemaphoreGive(feed->lock);
}

void camera_publish(camera_feed_t *feed, const uint8_t *jpeg, size_t len, unsigned width)
{
    if (xSemaphoreTake(feed->lock, 0) != pdTRUE) {
        return;
    }
    if (width == feed->selection && !feed->fault && len <= JPEG_LIMIT) {
        memcpy(feed->latest, jpeg, len);
        feed->length = len;
        feed->frame_time = esp_timer_get_time();
        feed->sequence++;
    }
    xSemaphoreGive(feed->lock);
}

static void power_guard(void *arg)
{
    camera_feed_t *feed = &usb_feed;
    while (gpio_get_level(USB_OC_N)) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    gpio_set_level(VBUS_EN, 0);
    xSemaphoreTake(feed->lock, portMAX_DELAY);
    feed->fault = "overcurrent";
    gpio_set_level(VBUS_EN, 0);
    feed->set_width(CAMERA_IDLE);
    report_locked(feed, status_locked(feed));
    xSemaphoreGive(feed->lock);
    ESP_LOGE(feed->tag, "USB fault, U25 power off until reset");
    vTaskDelete(NULL);
}

static bool send_all(int fd, const void *data, size_t len)
{
    const uint8_t *cursor = data;
    while (len) {
        int sent = send(fd, cursor, len, 0);
        if (sent <= 0) {
            return false;
        }
        cursor += sent;
        len -= sent;
    }
    return true;
}

typedef struct {
    uint32_t last_sequence;
    const char *last_status;
    int64_t status_time;
} stream_cursor_t;

static void select_width_locked(camera_feed_t *feed, unsigned width)
{
    if (width != feed->selection) {
        feed->length = 0;
        feed->selection = width;
        feed->capture_error = NULL;
        feed->set_width(width);
        report_locked(feed, status_locked(feed));
    }
}

/* FRAME returns one reply even when the sequence hasn't changed. */
static bool send_frame(camera_feed_t *feed, int fd, unsigned width, stream_cursor_t *cursor)
{
    char header[64];
    size_t bytes = 0;
    xSemaphoreTake(feed->lock, portMAX_DELAY);
    if (!feed->fault) {
        select_width_locked(feed, width);
    }
    int64_t now = esp_timer_get_time();
    if (feed->fault || !feed->length || now - feed->frame_time > STALE_US) {
        const char *status = feed->length && !feed->fault ? "stale" : status_locked(feed);
        report_locked(feed, status);
        if (cursor) {
            if (cursor->last_status && !strcmp(cursor->last_status, status) &&
                now - cursor->status_time < STATUS_INTERVAL_US) {
                xSemaphoreGive(feed->lock);
                return true;
            }
            cursor->last_status = status;
            cursor->status_time = now;
        }
        snprintf(header, sizeof(header), "STATUS %s\n", status);
    } else {
        report_locked(feed, "streaming");
        if (cursor) {
            if (!cursor->last_status && feed->sequence == cursor->last_sequence) {
                xSemaphoreGive(feed->lock);
                return true;
            }
            cursor->last_status = NULL;
            cursor->last_sequence = feed->sequence;
        }
        // Release the capture buffer before a slow client can block this task.
        bytes = feed->length;
        memcpy(feed->outgoing, feed->latest, bytes);
        snprintf(header, sizeof(header), "JPEG %lu %u\n", (unsigned long)feed->sequence, (unsigned)bytes);
    }
    xSemaphoreGive(feed->lock);
    return send_all(fd, header, strlen(header)) && send_all(fd, feed->outgoing, bytes);
}

static void stream_preview(camera_feed_t *feed, int fd, unsigned width)
{
    const char hello[] = "STREAM 1\n";
    const struct timeval timeout = {.tv_sec = 2};
    if (setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) ||
        !send_all(fd, hello, sizeof(hello) - 1)) {
        return;
    }
    stream_cursor_t cursor = {0};
    for (;;) {
        int64_t next = esp_timer_get_time() + FRAME_INTERVAL_US;
        if (!send_frame(feed, fd, width, &cursor)) {
            break;
        }
        // One STREAM command per connection. EOF or new input ends the stream.
        // A slow send consumes the pacing interval and the next pass takes the
        // newest camera frame, never a backlog of frames.
        int64_t remaining = next - esp_timer_get_time();
        struct timeval delay = {.tv_usec = remaining > 0 ? remaining : 0};
        fd_set read_set;
        FD_ZERO(&read_set);
        FD_SET(fd, &read_set);
        if (select(fd + 1, &read_set, NULL, NULL, &delay) != 0) {
            break;
        }
    }
}

static void serve_preview(camera_feed_t *feed, int fd)
{
    const struct timeval timeout = {.tv_sec = 5};
    const int nodelay = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));
    if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) ||
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout))) {
        return;
    }
    char line[16];
    size_t used = 0;
    bool preview_requested = false;
    while (used < sizeof(line) - 1) {
        int n = recv(fd, line + used, sizeof(line) - 1 - used, 0);
        if (n <= 0 || memchr(line + used, '\0', n)) {
            break;
        }
        used += n;
        if (line[used - 1] != '\n') {
            continue;
        }
        line[used - 1] = '\0';
        if (!strcmp(line, "STATUS")) {
            char reply[64];
            xSemaphoreTake(feed->lock, portMAX_DELAY);
            snprintf(reply, sizeof(reply), "STATUS %s\n", status_locked(feed));
            xSemaphoreGive(feed->lock);
            send_all(fd, reply, strlen(reply));
            break;
        }
        bool stream = !strncmp(line, "STREAM ", 7);
        if (!stream && strncmp(line, "FRAME ", 6)) {
            break;
        }
        const char *value = line + (stream ? 7 : 6);
        unsigned width;
        if (!strcmp(value, "0")) {
            width = 0;
        } else if (!strcmp(value, "640")) {
            width = 640;
        } else if (!strcmp(value, "1280")) {
            width = 1280;
        } else if (!strcmp(value, "1920")) {
            width = 1920;
        } else {
            break;
        }
        preview_requested = true;
        if (stream) {
            stream_preview(feed, fd, width);
            break;
        }
        used = 0;
        if (!send_frame(feed, fd, width, NULL)) {
            break;
        }
    }
    if (preview_requested) {
        xSemaphoreTake(feed->lock, portMAX_DELAY);
        if (!feed->fault) {
            select_width_locked(feed, CAMERA_IDLE);
        }
        xSemaphoreGive(feed->lock);
    }
}

static void preview_task(void *arg)
{
    camera_feed_t *feed = arg;
    struct sockaddr_in address = {
        .sin_family = AF_INET,
        .sin_addr.s_addr = htonl(INADDR_ANY),
        .sin_port = htons(feed->port),
    };
    int listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listener < 0 || bind(listener, (struct sockaddr *)&address, sizeof(address)) ||
        listen(listener, 1)) {
        if (listener >= 0) {
            close(listener);
        }
        ESP_LOGE(feed->tag, "Cannot listen on port %d", feed->port);
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(feed->tag, "%s preview listening on port %d", feed == &usb_feed ? "UVC" : "CSI", feed->port);
    for (;;) {
        int client = accept(listener, NULL, NULL);
        if (client < 0) {
            vTaskDelay(pdMS_TO_TICKS(250));
            continue;
        }
        serve_preview(feed, client);
        close(client);
    }
}

static bool start_usb(void)
{
    if (gpio_set_level(VBUS_EN, 0) != ESP_OK ||
        gpio_set_direction(VBUS_EN, GPIO_MODE_OUTPUT) != ESP_OK ||
        gpio_set_direction(USB_OC_N, GPIO_MODE_INPUT) != ESP_OK ||
        xTaskCreate(power_guard, "usb_oc", 3072, NULL, 18, NULL) != pdPASS) {
        return false;
    }
    xSemaphoreTake(usb_feed.lock, portMAX_DELAY);
    if (!gpio_get_level(USB_OC_N)) {
        usb_feed.fault = "overcurrent";
    }
    bool ready = !usb_feed.fault && gpio_set_level(VBUS_EN, 1) == ESP_OK;
    xSemaphoreGive(usb_feed.lock);
    if (ready && !uvc_camera_start()) {
        gpio_set_level(VBUS_EN, 0);
        return false;
    }
    return ready;
}

static void start_feed(camera_feed_t *feed, bool (*start)(void))
{
    feed->selection = CAMERA_IDLE;
    feed->presence = feed == &usb_feed ? "not_found" : "waiting";
    feed->lock = xSemaphoreCreateMutex();
    if (!feed->lock) {
        ESP_LOGE(feed->tag, "No memory for camera lock");
        return;
    }
    feed->latest = heap_caps_malloc(JPEG_LIMIT * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!feed->latest) {
        feed->fault = "no_memory";
    } else {
        feed->outgoing = feed->latest + JPEG_LIMIT;
        if (!start()) {
            xSemaphoreTake(feed->lock, portMAX_DELAY);
            if (!feed->fault) {
                feed->fault = "error";
            }
            xSemaphoreGive(feed->lock);
        }
    }
    xSemaphoreTake(feed->lock, portMAX_DELAY);
    report_locked(feed, status_locked(feed));
    xSemaphoreGive(feed->lock);
    if (xTaskCreate(preview_task, feed->tag, 4096, feed, 5, NULL) != pdPASS) {
        ESP_LOGE(feed->tag, "Could not create preview server");
    }
}

void camera_server_start(void)
{
    start_feed(&usb_feed, start_usb);
    start_feed(&csi_feed, csi_camera_start);
}
