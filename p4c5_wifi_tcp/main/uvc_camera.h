#pragma once

#include <stdbool.h>

/* Start once after configuring the board's VBUS and overcurrent protection. */
bool uvc_camera_start(void);
/* 0 selects automatically, 640/1280/1920 request VGA/720p/1080p. */
void uvc_camera_set_width(unsigned width);
