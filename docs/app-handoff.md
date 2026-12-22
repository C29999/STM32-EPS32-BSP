# 应用层交接 · STM32F407 和 ESP32-P4/C5

> **先保持样板断电。** 12 月 19 日现场记录提到，电池输入 25 V 时疑似 ADC 测点约 10 V，测点归属与损伤情况尚未确认。断开电池、执行器电源、USB、USB-TTL 和 ST-LINK，确认电容放电后，由硬件同事核对 PC0、分压网络和模拟开关。排险前不要上电或复现该工况。可以先做下列软件测试。

## 从哪里开始

| 开发目标 | 工程与入口 | 约束 |
| --- | --- | --- |
| F407 业务逻辑 | [构建和测试](../f407_eide/README.md) · [app_bringup.c](../f407_eide/App/Src/app_bringup.c) · [BSP](../f407_eide/BSP/README.md) | 主工程在 `app_bringup_init()` 初始化，在 `app_bringup_process()` 周期调度。避免长时间阻塞主循环。 |
| P4 网络、视频、CAN | [综合工程](../p4c5_wifi_tcp/README.md) · [app_main](../p4c5_wifi_tcp/main/wifi_tcp_main.c) · [视频服务](../p4c5_wifi_tcp/main/camera_server.c) | ESP-IDF 6.1.1，目标 esp32p4，16 MB Flash。C5 沿用 ESP-Hosted 2.12.9 从机。 |
| 电脑联调 | [github-desk](https://github.com/C29999/github-desk) · `python app.py --page camera` | 安装该仓库 requirements.txt，按需切换 `can`、`battery`、`esp` 页面。 |

请整体克隆 BSP 仓库。P4 综合工程复用 [common](../common/) 和 [P4 BSP](../p4_espidf/components/bsp/)。独立的 [P4 CAN 示例](../p4_espidf/README.md) 使用另一套分区，禁止混用烧录清单。F407 的 `can_hsi`、`battery_uart` 是独立镜像，烧录会替换主程序，电池串口程序不运行 CAN。

## 不接板复现

1. 在 F407 工程目录用 Windows 本机 GCC 跑 `./tests/run_host_tests.ps1`，工具路径按 [F407 说明](../f407_eide/README.md) 配置。ARM 工具链用于编译目标镜像。
2. 在 ESP-IDF 6.1.1 终端进入 `p4c5_wifi_tcp`，运行 `idf.py build`。联网前用 `idf.py menuconfig` 配置本机 Wi-Fi 并重新构建。固件含凭据，避免共享生成的镜像或 `sdkconfig`。
3. 在上位机仓库的 Python 环境中运行 `python -m unittest discover -s tests -p "test_rov*.py"`，用本机模拟设备测试发现、换 IP 和重连。

## 业务接口

- **F407** 在主循环调用 [app_can_comm_send_data / app_can_comm_receive](../f407_eide/App/Inc/app_can_comm.h)。保留已有的周期处理，勿在其他地方同时读取底层 CAN 队列。
- **P4** 在 `can_task` 串行调用 [bsp_can_service / bsp_can_send_data / bsp_can_receive_data](../p4_espidf/components/bsp/include/bsp_can.h)。当前收到 DATA 后仅打印调试信息，应用可在此处投递给业务队列。
- **CAN** 使用 500 kbit/s、标准 11 位数据帧。节点 1、2、3 依次为 F407、P4、电脑。每条 DATA 可带 0 至 6 字节，返回成功仅表示提交。命令号、业务应答、超时、重复处理和执行器安全策略需要另行约定。见[协议及示例](can-protocol.md)。
- **网络** 默认 UDP 3336 发现，TCP 3333 为回显和 OTA，3334 为 USB 视频，3335 为 CSI 视频。视频用 `STATUS` 查询、`STREAM 0` 取流，命令以 LF 结束。[完整报文](../p4c5_wifi_tcp/README.md)包含设备 ID、图像分帧和错误状态。当前服务无身份认证，限隔离的可信网络。

## 实板验收仍需完成

| 项目 | 已知情况 | 通过判据 |
| --- | --- | --- |
| 双 MCU CAN | 现场未确认互通。LED 或单独的 0x410 帧只能说明尝试发送。 | 先分别验证电脑与两端的 PING，再记录 F407 的 0x212 与 P4 的 0x321，750 ms 内版本、序号与令牌匹配。断开电脑后复核两端在线状态。 |
| 视频 | USB DF100 曾收到 JPEG，播放时出现断流。CSI 和双摄并发待验证。 | 分别确认单摄首帧、连续帧，再同时观察两路帧号和画面持续更新。 |
| 发现与重连 | 已做电脑端模拟测试，实际无线环境待测。 | 两板同时在线时选定一块，断网并更换 IP 后仅恢复原设备。 |
| 电池 | 采样支路有过压风险，实板未通过。 | 硬件排险后按[采样说明](f407-battery.md)标定，核对[串口状态](../f407_eide/battery_uart/README.md)和万用表读数。只有 OK 代表有效读数。 |
