# 作为ESP-IDF外部组件使用；此组件不包含TWAI驱动或任何板级引脚配置。
idf_component_register(SRCS "can_protocol.c" "can_link.c" INCLUDE_DIRS ".")
