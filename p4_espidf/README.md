# 自研 P4C5 + F407 双主控板 CAN BSP

ESP32-P4 使用 GPIO20 发送、GPIO21 接收。投板连接表中 U8 的 29、30 脚分别接 U17 的 D、R。板上两颗 MCU 共用 500 kbit/s 经典 CAN，P4 节点地址为 2，F407 为 1，USB-CAN 上位机为 3。

## 构建

进入 `p4_espidf` 目录，在 ESP-IDF 6.1.1 终端执行 `idf.py build`。工程直接编译 F407 同用的 `Firmware/dual_mcu_board/common`。换工作目录时可用 `idf.py -DDUAL_MCU_COMMON_DIR=<common目录的绝对路径> reconfigure` 更新依赖路径。

当前 sdkconfig 选择 P4 最低芯片修订 v3.1，镜像配置 Flash 容量为 2 MB。上板时用 `esptool --chip esp32p4 -p COMx flash-id` 核对芯片修订和 Flash 容量，再使用对应配置执行 `idf.py -p COMx flash monitor`。将 COMx 换成实物端口。

## 联调

1. F407 运行公共协议 V1 固件，P4 启动后，串口应出现 `CAN node 2 ready`。P4 收到 F407 的有效消息后打印 `F407 online`，失联约三秒后打印 `F407 offline`。
2. 用 USB-CAN 以标准数据帧观测，P4 每秒广播心跳 ID `0x620`，F407 心跳为 `0x610`。两颗 MCU 可在上位机断开时继续通信。
3. 从上位机发送 ID `0x232`、DLC 6、数据 `01 2A 78 56 34 12`。预期 P4 以 ID `0x323` 原样回送这六个字节。再向 ID `0x432` 发送 `01 2B AA 55`，P4 串口应打印源节点 3、序号 43 和业务数据 `AA 55`。

应用入口在 `main/hello_world_main.c`。同一任务依次调用 `bsp_can_init`、持续调用 `bsp_can_service`，通过 `bsp_can_send_data` 和 `bsp_can_receive_data` 收发最多 6 字节的业务载荷。发送接口返回提交结果。接收队列满时丢弃新帧，DATA 为尽力交付。
