idf_component_register(SRCS "wifi_tcp_main.c" "uvc_camera.c" "camera_server.c"
                            "csi_board.c" "ov2710.c" "csi_camera.c"
                       PRIV_REQUIRES bsp lwip esp_wifi nvs_flash app_update esp_https_ota esp_http_client
                                     esp_driver_i2c esp_driver_cam esp_driver_isp esp_driver_jpeg esp_hw_support
                                     esp_driver_gpio esp_timer espressif__usb espressif__usb_host_uvc
                       INCLUDE_DIRS ".")
