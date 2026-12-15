idf_component_register(SRCS "bsp.c" "bsp_can.c"
                       INCLUDE_DIRS "include"
                       REQUIRES common
                       PRIV_REQUIRES esp_hw_support esp_system log spi_flash esp_driver_twai esp_timer freertos
                       REQUIRED_IDF_TARGETS esp32p4)
