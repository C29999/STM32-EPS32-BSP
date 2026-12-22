/* ESP32-P4 joins an access point through the on-board ESP32-C5 co-processor
 * and serves a small line-oriented TCP console on CONFIG_APP_TCP_PORT.
 *
 * The P4 has no radio. esp_wifi calls here are forwarded by ESP-Hosted over
 * the internal SDIO link, and the IP stack still runs on the P4.
 *
 * One command updates the firmware over the same link:
 *     ota http://<pc-ip>:8000/p4c5_wifi_tcp.bin
 */

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "esp_event.h"
#include "esp_http_client.h"
#include "esp_https_ota.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "lwip/sockets.h"
#include "nvs_flash.h"
#include "bsp_can.h"
#include "camera_server.h"

#define WIFI_SSID   CONFIG_APP_WIFI_SSID
#define WIFI_PASS   CONFIG_APP_WIFI_PASSWORD
#define TCP_PORT    CONFIG_APP_TCP_PORT
#define DISCOVERY_PORT 3336
#define DISCOVERY_PREFIX "ROV_DISCOVER 1 "
#define NONCE_LENGTH 16
#define CONNECTED   BIT0

static const char *TAG = "p4c5";
static EventGroupHandle_t wifi_events;

static const char *ip4_text(const esp_ip4_addr_t *address, char *buffer, size_t size)
{
    return esp_ip4addr_ntoa(address, buffer, size);
}

static void on_wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *lost = data;
        ESP_LOGW(TAG, "disconnected (reason %d), retrying in 3 s", lost->reason);
        xEventGroupClearBits(wifi_events, CONNECTED);
        vTaskDelay(pdMS_TO_TICKS(3000));
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *got = data;
        char text[16];
        ESP_LOGI(TAG, "got address %s", ip4_text(&got->ip_info.ip, text, sizeof(text)));
        xEventGroupSetBits(wifi_events, CONNECTED);
    }
}

static void wifi_join(void)
{
    wifi_events = xEventGroupCreate();

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                        on_wifi_event, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                                        on_wifi_event, NULL, NULL));

    wifi_config_t cfg = {
        .sta = {
            .threshold.authmode = WIFI_AUTH_WPA2_PSK,
            .sae_pwe_h2e = WPA3_SAE_PWE_BOTH,
        },
    };
    strlcpy((char *)cfg.sta.ssid, WIFI_SSID, sizeof(cfg.sta.ssid));
    strlcpy((char *)cfg.sta.password, WIFI_PASS, sizeof(cfg.sta.password));

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &cfg));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_LOGI(TAG, "joining \"%s\"", WIFI_SSID);
}

static bool discovery_request(const char *packet, int len)
{
    const size_t prefix_len = sizeof(DISCOVERY_PREFIX) - 1;
    if (len != prefix_len + NONCE_LENGTH + 1 ||
        memcmp(packet, DISCOVERY_PREFIX, prefix_len) != 0 || packet[len - 1] != '\n') {
        return false;
    }
    for (size_t i = prefix_len; i < prefix_len + NONCE_LENGTH; ++i) {
        char c = packet[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
            return false;
        }
    }
    return true;
}

static void discovery_listen(int fd, const uint8_t *mac)
{
    const struct sockaddr_in address = {
        .sin_family = AF_INET,
        .sin_addr.s_addr = htonl(INADDR_ANY),
        .sin_port = htons(DISCOVERY_PORT),
    };
    const struct timeval timeout = { .tv_sec = 1 };
    if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) != 0 ||
        bind(fd, (const struct sockaddr *)&address, sizeof(address)) != 0) {
        ESP_LOGW(TAG, "UDP discovery setup failed: errno %d", errno);
        return;
    }
    ESP_LOGI(TAG, "ROV discovery listening on UDP %d", DISCOVERY_PORT);
    int64_t next_reply = 0;
    int64_t next_rssi = 0;
    int rssi = 0;
    while (xEventGroupGetBits(wifi_events) & CONNECTED) {
        // One extra byte makes truncated oversized datagrams fail the strict length check.
        char packet[sizeof(DISCOVERY_PREFIX) + NONCE_LENGTH + 1];
        struct sockaddr_in peer;
        socklen_t peer_len = sizeof(peer);
        int len = recvfrom(fd, packet, sizeof(packet), 0, (struct sockaddr *)&peer, &peer_len);
        if (len < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
                continue;
            }
            ESP_LOGW(TAG, "UDP discovery receive failed: errno %d", errno);
            return;
        }
        if (!discovery_request(packet, len) || peer.sin_port == 0) {
            continue;
        }
        int64_t now = esp_timer_get_time();
        if (now < next_reply) {
            continue;
        }
        next_reply = now + 100000;  // At most ten replies/s per board.
        if (now >= next_rssi) {
            // Reading RSSI crosses the SDIO link to the C5.
            if (esp_wifi_sta_get_rssi(&rssi) != ESP_OK || rssi > 0 || rssi < -127) {
                rssi = 0;
            }
            next_rssi = now + 1000000;
        }
        char reply[96];
        int size = snprintf(reply, sizeof(reply),
                            "ROV_HERE 1 %.*s %02X%02X%02X%02X%02X%02X %d %d %d %d\n",
                            NONCE_LENGTH, packet + sizeof(DISCOVERY_PREFIX) - 1,
                            mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
                            TCP_PORT, UVC_PREVIEW_PORT, CSI_PREVIEW_PORT, rssi);
        if (size > 0 && size < sizeof(reply) && (xEventGroupGetBits(wifi_events) & CONNECTED)) {
            if (sendto(fd, reply, size, MSG_DONTWAIT, (struct sockaddr *)&peer, peer_len) < 0) {
                ESP_LOGD(TAG, "UDP discovery reply failed: errno %d", errno);
            }
        }
    }
}

static void discovery_task(void *arg)
{
    uint8_t mac[6];
    if (esp_efuse_mac_get_default(mac) != ESP_OK) {
        ESP_LOGE(TAG, "P4 factory MAC unavailable, discovery disabled");
        vTaskDelete(NULL);
        return;
    }
    for (;;) {
        xEventGroupWaitBits(wifi_events, CONNECTED, pdFALSE, pdTRUE, portMAX_DELAY);
        int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (fd < 0) {
            ESP_LOGW(TAG, "UDP discovery socket failed: errno %d", errno);
        } else {
            discovery_listen(fd, mac);
            close(fd);
        }
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}

static void ota_update(int client, const char *url)
{
    const char *started = "OTA start\r\n";
    send(client, started, strlen(started), 0);
    ESP_LOGI(TAG, "pulling update from %s", url);

    esp_http_client_config_t http = {
        .url = url,
        .timeout_ms = 20000,
        .keep_alive_enable = false,
    };
    esp_https_ota_config_t config = {
        .http_config = &http,
    };

    esp_err_t result = esp_https_ota(&config);
    if (result == ESP_OK) {
        ESP_LOGI(TAG, "update written, rebooting");
        close(client);
        vTaskDelay(pdMS_TO_TICKS(200));
        esp_restart();
    }
    ESP_LOGE(TAG, "update failed: %s", esp_err_to_name(result));
    char reply[64];
    int length = snprintf(reply, sizeof(reply), "OTA failed: %s\r\n", esp_err_to_name(result));
    send(client, reply, length, 0);
}

/* Echo a plain line, or treat "ota <url>" as a firmware update request. */
static void handle_line(int client, const char *line)
{
    if (strncmp(line, "ota ", 4) == 0) {
        ota_update(client, line + 4);
        return;
    }
    ESP_LOGI(TAG, "rx: %s", line);
    send(client, line, strlen(line), 0);
    send(client, "\r\n", 2, 0);
}

static void serve_client(int client)
{
    char pending[300];
    size_t used = 0;
    const char *hello = "P4C5 TCP ready. Type a line, or: ota http://pc-ip:8000/p4c5_wifi_tcp.bin\r\n";
    send(client, hello, strlen(hello), 0);

    while (used < sizeof(pending) - 1) {
        int received = recv(client, pending + used, sizeof(pending) - 1 - used, 0);
        if (received <= 0) {
            break;
        }
        used += received;
        pending[used] = '\0';

        char *newline;
        while ((newline = strchr(pending, '\n')) != NULL) {
            *newline = '\0';
            size_t length = newline - pending;
            if (length > 0 && pending[length - 1] == '\r') {
                pending[length - 1] = '\0';
            }
            handle_line(client, pending);
            memmove(pending, newline + 1, used - length);
            used -= length + 1;
        }
    }
    ESP_LOGI(TAG, "client closed");
    close(client);
}

static void tcp_server(void *argument)
{
    xEventGroupWaitBits(wifi_events, CONNECTED, pdFALSE, pdTRUE, portMAX_DELAY);

    int listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listener < 0) {
        ESP_LOGE(TAG, "socket() failed: errno %d", errno);
        vTaskDelete(NULL);
        return;
    }

    struct sockaddr_in address = {
        .sin_family = AF_INET,
        .sin_addr.s_addr = htonl(INADDR_ANY),
        .sin_port = htons(TCP_PORT),
    };
    if (bind(listener, (struct sockaddr *)&address, sizeof(address)) != 0 ||
        listen(listener, 1) != 0) {
        ESP_LOGE(TAG, "bind/listen on %d failed: errno %d", TCP_PORT, errno);
        close(listener);
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "listening on port %d", TCP_PORT);

    for (;;) {
        struct sockaddr_in peer;
        socklen_t length = sizeof(peer);
        int client = accept(listener, (struct sockaddr *)&peer, &length);
        if (client < 0) {
            ESP_LOGW(TAG, "accept failed: errno %d", errno);
            continue;
        }
        char text[16];
        ESP_LOGI(TAG, "client from %s:%d",
                 ip4_text((esp_ip4_addr_t *)&peer.sin_addr, text, sizeof(text)),
                 ntohs(peer.sin_port));
        serve_client(client);
    }
}

/* Keep all TWAI/link calls in one task, independent of Wi-Fi and camera traffic. */
static void can_task(void *arg)
{
    esp_err_t err;
    while ((err = bsp_can_init()) != ESP_OK) {
        ESP_LOGE(TAG, "CAN initialization failed: %s", esp_err_to_name(err));
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
    ESP_LOGI(TAG, "CAN node 2 ready, 500 kbit/s, TX GPIO20, RX GPIO21");
    for (;;) {
        // The BSP replies to PING and publishes a heartbeat even with no incoming data.
        err = bsp_can_service();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "CAN service: %s", esp_err_to_name(err));
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        can_message_t message;
        if (bsp_can_receive_data(&message)) {
            ESP_LOGD(TAG, "CAN DATA from node %u, seq %u, %u bytes",
                     message.source, message.sequence, message.length);
        }
    }
}

void app_main(void)
{
    esp_err_t nvs = nvs_flash_init();
    if (nvs == ESP_ERR_NVS_NO_FREE_PAGES || nvs == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        nvs = nvs_flash_init();
    }
    ESP_ERROR_CHECK(nvs);

    if (xTaskCreate(can_task, "can_link", 4096, NULL, 7, NULL) != pdPASS) {
        ESP_LOGE(TAG, "CAN task creation failed");
    }

    if (strcmp(WIFI_SSID, "myssid") == 0) {
        ESP_LOGW(TAG, "still using the placeholder SSID, set it with idf.py menuconfig");
    }
    ESP_LOGI(TAG, "running from partition \"%s\"", esp_ota_get_running_partition()->label);
    wifi_join();
    xTaskCreate(tcp_server, "tcp_server", 4096, NULL, 5, NULL);
    camera_server_start();
    if (xTaskCreate(discovery_task, "rov_discovery", 4096, NULL, 4, NULL) != pdPASS) {
        ESP_LOGE(TAG, "UDP discovery task creation failed");
    }
}
