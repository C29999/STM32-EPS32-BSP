# ESP32-P4 工程预留

本目录尚未建立ESP-IDF固件工程，也未编译或烧录ESP32。核心板具体版本（资料中的P4C5）、
P4的CAN TX/RX GPIO以及实际ESP-IDF版本应在编写TWAI端口前核对。

通信基础已放在 [common](../common/README.md)，地址固定为`CAN_NODE_ESP32=2`。
不必等待电脑启动；初始化自身CAN端口后即可处理F407的PING、收发业务数据并每秒发送心跳。
两MCU使用经典CAN 500k，不能把Wi-Fi协处理器C5未经确认地当作这个CAN节点。

后续ESP-IDF接入要求：

1. 创建真实P4工程，使用经核实的GPIO和板上收发器，正常/主动模式、经典CAN、500k。
2. 将`../common`加入项目的`EXTRA_COMPONENT_DIRS`；组件中只有纯C协议，不依赖HAL。
3. 从一个通信任务调用`can_link_init(..., CAN_NODE_ESP32, ...)`、`can_link_on_frame`及`can_link_poll`。
4. TWAI接收回调只缓存数据，任务中剔除扩展/远程/FD帧后转换为`can_protocol_frame_t`；不要在ISR运行协议。
5. 发送端口须同步复制帧并立即返回是否提交；本地排队/重发要有期限，勿让超时旧PING长期滞留。
   具体使用哪个TWAI API和如何取消待发帧，应按选定IDF版本实现并测试。
6. 毫秒数取本机单调时钟的低32位；勿由主机提供时基，勿等待主机握手才启动心跳或响应。
7. DATA回调复制消息到应用队列；电源/控制等副作用业务在业务层执行，定义应答和幂等策略。
8. 按 [三节点验收](../docs/can-protocol.md) 验证无主机、主机插拔、两个MCU分别掉线和恢复。

本次只交付可复用协议和端口契约，不把主机模拟测试当作ESP32硬件适配已经完成。
