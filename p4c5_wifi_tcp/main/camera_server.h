#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <limits.h>

#define CAMERA_IDLE UINT_MAX
#define JPEG_LIMIT (512U * 1024)
#define UVC_PREVIEW_PORT 3334
#define CSI_PREVIEW_PORT 3335

typedef struct camera_feed camera_feed_t;
extern camera_feed_t usb_feed;
extern camera_feed_t csi_feed;

void camera_server_start(void);
void camera_publish(camera_feed_t *feed, const uint8_t *jpeg, size_t len, unsigned width);
void camera_presence(camera_feed_t *feed, bool attached);
void camera_start_failed(camera_feed_t *feed, const char *reason);
void camera_capture_error(camera_feed_t *feed, unsigned width, const char *error);
