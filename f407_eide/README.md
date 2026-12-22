# STM32F407VET6 应用层交接

应用开发从 [App/Src/app_bringup.c](App/Src/app_bringup.c) 开始。主程序使用 8 MHz 外部晶振，经 PLL 和分频得到 16 MHz HCLK。两个诊断目标使用 16 MHz 内部 HSI，各自有独立的 `main()`，烧录会替换主程序。

> **上电前确认 PC0 采样输入安全。** 原板存在过压风险，先断开电池和执行器。分压电路未经核实前，任何固件都不能保护引脚免受过压损坏。参阅[电池采样注意事项](battery_uart/README.md)。

## 构建与测试

保留仓库中同级的 [common](../common/) 目录。Windows 下使用 VS Code、EIDE 和 Arm GNU Toolchain 10.3-2021.10 打开 [f407_bringup.code-workspace](f407_bringup.code-workspace)，在 EIDE 选择 `Debug` 并构建，产物为 `build/Debug/f407_bringup.hex`。EIDE 的源码目录已排除两个独立诊断入口，无需手动导入。

在 `f407_eide` 目录下使用 PowerShell 运行下列命令。测试使用 PATH 中的主机 MinGW GCC，可用 `-Compiler` 指定其绝对路径。诊断构建默认使用 EIDE 安装的 Arm GCC，可用 `-Bin` 指定工具链的 bin 目录。脚本仅构建或运行主机测试，不连接硬件。

```powershell
& ./tests/run_host_tests.ps1
& ./battery_uart/test.ps1
& ./can_hsi/build.ps1
& ./battery_uart/build.ps1
```

## 应用层接口

- [Core/Src/main.c](Core/Src/main.c) 完成外设初始化，依次调用 `bsp_board_init()` 和 `app_bringup_init()`。保持主循环持续调用 `app_bringup_process()`，避免阻塞 CAN 收发、PWM 超时保护和传感器调度。
- [app_can_comm.h](App/Inc/app_can_comm.h) 提供 `app_can_comm_send_data()` 和 `app_can_comm_receive()`。只在主循环调用。每帧业务载荷最多 6 字节，接收队列深度 8，满时丢弃新消息。提交成功只表示本地接受发送请求，业务层需自行定义应答。勿同时调用 `bsp_can_receive()` 抢读。详见 [CAN 协议](../docs/can-protocol.md)。
- PWM 输出上电默认关闭。超声波需确认传感器协议后显式启动轮询。参阅 [BSP 接口说明](BSP/README.md)。

## 诊断目标和验证范围

| 目标 | 构建产物 | 仅用于 |
| --- | --- | --- |
| [CAN_HSI](can_hsi/main.c) | `build/CAN_HSI/f407_can_hsi.hex` | CAN1，PD0 RX、PD1 TX，500 kbit/s，关闭硬件自动重发。每 100 ms 尝试发送标准帧 `0x410`，保留心跳和 PING。LED3 仅指示发送尝试。 |
| [BATTERY_UART](battery_uart/README.md) | `build/BATTERY_UART/f407_battery_uart.hex` | PC0 采样，PA9 单向输出 `$BAT`，115200 8N1。仅 `OK` 可作为新样本。 |

交接时从仓库源码重新构建了主程序和两个诊断目标，三套 BIN、HEX 均与 2026-12-19 留存的对应构建文件逐一比对一致。八套主机回归和 BAT 串口报文测试通过，覆盖主机先上线、P4 后加入等模拟场景。此次没有刷写实板。F407 与 P4 的 CAN 双向通信仍待实板验证，电池分压、参考电压和测量精度也需硬件确认。
