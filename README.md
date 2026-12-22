# Dual MCU Board Firmware

目标：为自研 STM32F407 + ESP32-P4C5 双 MCU 主板建立可复现的 BSP、驱动、RTOS 和通信工程。

## 应用层开发入口

**[先读交接说明](docs/app-handoff.md)**。电池采样测点曾报告过压，排险前保持断电。双 MCU CAN、双摄并发和自动发现仍需实板验证。

- [STM32F407](f407_eide/README.md) 的应用从 `App/` 开始。CAN_HSI 和 BATTERY_UART 仅用于独立诊断。
- [ESP32-P4 综合工程](p4c5_wifi_tcp/README.md) 包含 C5 联网、CAN、USB / CSI 视频和 UDP 发现，使用 16 MB 分区配置。
- [上位机](https://github.com/C29999/github-desk) 提供设备发现和双摄预览。[P4 独立 CAN 工程](p4_espidf/README.md) 保留供单项联调，烧录清单与综合工程不可混用。

## 早期开发与验收记录（2026-12-07 至 12-08）

2026-12-07 已完成 BSP 分层和中文接口注释，通过 CubeMX 重新生成及 USER CODE 保留检查、
五套主机逻辑测试；接入 CAN 后 EIDE 完整重编译为 32 个 C 文件 + 1 个汇编文件，0 错误、0 警告。
ELF、HEX、BIN、MAP 均已生成；尚未执行实板烧录、断点或 LED 验证。

当前配置为设计资料中的 STM32F407VET6、512 KiB Flash、128 KiB 普通 SRAM；
64 KiB CCM 暂不使用。固件使用板载 HSE 8 MHz，经 PLL 得 SYSCLK 32 MHz，再经 AHB /2，
内核和外设总线保持16 MHz。PE3 / D642高电平亮，每500ms翻转；晶振装配与启动仍需上板确认。
PC0 / ADC1_IN10 已接入电池电压 BSP，App 每 1000ms 读取 16 次平均并保存调试观察值。
模块测量保护后母线电压，使用有限超时的同步采样；默认参考电压未标定，板卡仍在打样。
CAN1 使用 PD0/PD1 和板上 SN65HVD230，默认500k；已封装中断接收队列、非阻塞发送和错误统计。
F407、ESP32、电脑使用地址1/2/3；F407独立发0x610心跳、探测ESP32，电脑缺席不阻塞双MCU。
原0x700/701/702已停用，电脑对F407使用0x231 PING/0x313 PONG；详见 [三节点协议](docs/can-protocol.md)。
ESP32-P4 TWAI 端口与 F407 共用 CAN 协议，构建与联调步骤见 [P4 工程说明](p4_espidf/README.md)。电脑 USB-CAN 驱动待接入。
接线、终端电阻、模块固件区别和验收步骤见 [CAN联调说明](docs/f407-can.md)。

2026-12-08 增加五路共享RS485超声波BSP：USART3中断收发、纯C候选Modbus解析、
逐路轮询与有效性/过期统计。默认只接收，五槽禁用、协议未确认，不自动发送探头命令。
新增与原有主机测试通过，CubeMX保留检查通过，EIDE完整构建37个C文件+1个汇编文件成功。
实际探头型号、地址设置/保存、供电、协议和声学时序仍待确认；没有实板测距结果。
详见 [超声波接口与单探头到五探头验收](docs/f407-ultrasonic.md)。

2026-12-08 增加五路推进器和两路舵机 PWM BSP：TIM1/TIM9/TIM3、微秒脉宽、
逐路范围检查、命令超时锁存及故障关闭。默认七路零脉宽、无设备配置；确认型号/参数后显式启用。
现有及新增主机测试通过，CubeMX USER CODE 保留检查通过，EIDE 完整构建43个C文件+1个汇编成功。
没有实板波形或执行器验证，详见 [PWM接口与首板步骤](docs/f407-pwm-actuators.md)。

## 打开和编译

在 VS Code 中打开 [`f407_bringup.code-workspace`](f407_eide/f407_bringup.code-workspace)，
不要只打开上级空目录。

1. 在 EIDE 工程树确认 `f407_bringup` / `Debug`。
2. 点击 EIDE 的“编译”，或按 `Ctrl+Shift+B` 运行默认任务 `EIDE: Build F407`。
3. 检查 `f407_eide/build/Debug/f407_bringup.elf`、`.hex`、`.bin`。

参考工具链为 GNU Arm Embedded Toolchain **10.3-2021.10**，默认位于
`${userHome}/.eide/tools/gcc_arm_10.3_2021.10`。
工作区使用 `${userHome}` 表达路径；其他电脑安装同版本并调整 EIDE 的工具链路径即可。
CMSIS、HAL 和启动文件的所需源码已随项目保存，日常编译不需要联网下载。

## CubeMX 配置与重新生成

用 CubeMX 打开 [`f407_bringup.ioc`](f407_eide/f407_bringup.ioc)，修改配置并保存。
在 `f407_eide` 目录运行：

```powershell
& '.\tools\generate_cubemx.ps1' -CubeMxDirectory "$env:LOCALAPPDATA\Programs\STM32CubeMX"
```

其他电脑替换为自己的 CubeMX 安装路径。脚本先备份、在临时目录生成并检查 USER CODE，
通过后更新 Core，再使用 EIDE 完整重编译。已验证 CubeMX 6.12.1 的这条 CLI 流程；
GUI 完整工程生成和 Makefile 构建尚未验证，详见 [CubeMX 工作流](docs/cubemx-workflow.md)。

## 代码分层与接口

完整的模块入口、周期服务归属、返回值和重复初始化约定见 [BSP 阅读与使用说明](f407_eide/BSP/README.md)。

从 [`main.c`](f407_eide/Core/Src/main.c) 开始，沿调用关系阅读：

`Reset_Handler → SystemInit → main → 复位原因记录 → HAL_Init → SystemClock_Config → MX_GPIO_Init → MX_ADC1_Init → MX_CAN1_Init → MX_USART3_UART_Init → MX_TIM1/3/9_Init → bsp_board_init → app_bringup_init`

主循环调用 `app_bringup_process()`，维护PWM命令期限、处理CAN联调和超声波状态机，并通过HAL tick调度心跳和电池采样，不调用HAL_Delay。
电池读取本身会有限阻塞，时序约束见 [电池采样说明](docs/f407-battery.md)。

| 层 / 文件 | 职责与接口 |
| --- | --- |
| `Core/` | CubeMX 维护时钟、GPIO、MSP 和中断；自有接入代码放在 USER CODE 块 |
| `BSP/Inc/board_pins.h` | 复用 CubeMX 的 LED / BAT_ADC 引脚标签，管理有效电平与电池前端阻值 |
| `BSP/Inc/bsp_battery.h` | 原始值读取、16 次平均、电压换算、等待与错误状态 |
| `BSP/Inc/bsp_can.h`、`bsp_can_irq.h` | 经典CAN收发、64帧接收队列、状态统计及HAL回调桥接 |
| `BSP/Inc/bsp_rs485.h`、`bsp_rs485_irq.h` | USART3中断收发、TC切向、接收队列及故障恢复 |
| `BSP/Inc/bsp_ultrasonic.h`、`bsp_ultrasonic_protocol.h` | 五槽候选协议轮询、纯C解析及逐路快照；默认禁发 |
| `BSP/Inc/bsp_thruster.h`、`bsp_servo.h`、`bsp_pwm.h` | 五路推进器、两路舵机、共享PWM管理；默认无控制脉冲 |
| `BSP/Inc/bsp_led.h` | `bsp_led_init/set/toggle`，通过 HAL 操作 LED |
| `BSP/Inc/bsp_board.h` | `bsp_board_init/millis`，记录系统时钟并提供毫秒时间 |
| `BSP/Inc/bsp_diagnostics.h` | 记录启动阶段、复位原因、异常寄存器和断言位置 |
| `App/Inc/app_bringup.h` | `app_bringup_init/process`，管理 500 ms 心跳与 1000 ms 电池采样 |
| `App/Inc/app_can_comm.h` | 三节点协议适配、独立ESP32探测、业务消息队列 |
| `common/can_protocol.h`、`can_link.h` | 三端共用寻址/编码、心跳与每目标PING事务，无HAL依赖 |
| `Startup/`、`Linker/` | 启动和内存布局，当前栈预留 4096 B、堆为 0 |
| `Drivers/` | 保留许可证和固定版本的上游 CMSIS / HAL 源码 |

公开 BSP / App 函数的中文注释写在头文件中，说明用途、参数、返回值和调用前提；
关键实现、初始化顺序和异常入口也有中文说明。GPIO 模式由 `MX_GPIO_Init()` 配置，
`bsp_led_init()` 只设置初始灭灯状态，避免重复配置引脚。

App、BSP 和四个含自有逻辑的 Core C 文件使用 `-Wall -Wextra -Werror`；
上游源码使用 `-Wall`。格式约定放在 `.editorconfig` 和 `.clang-format`，第三方文件保持原始内容。

## 主机逻辑测试

在 `f407_eide` 目录运行；参数必须是 Windows 主机 GCC，不能使用 ARM 交叉编译器：

```powershell
& '.\tests\run_host_tests.ps1' -Compiler 'D:\msys64\mingw64\bin\gcc.exe'
```

测试直接编译 App / BSP，使用 HAL / CMSIS 替身覆盖 499/500 ms 边界、延迟轮询、
时间和计数回绕、重新初始化、LED 极性及故障记录。该测试不验证真实中断、电气连接或实板时序。
电池独立测试覆盖 16380 个换算点、平均、上电等待、HAL 错误清理、满量程和失败时输出保护；
App 测试另行验证采样周期及旧数据状态。
CAN测试覆盖收发边界、队列溢出与回绕、PRIMASK恢复、HAL错误、bus-off、初始化失败路径；
新测试覆盖三节点定向/广播、主机缺席/拔除/重连、目标缺席、有限重试/总期限、业务队列与邮箱取消。
实际双MCU及USB-CAN通信尚待首板；DATA业务ACK、去重和分片留待具体业务定义。
超声波新增两套测试覆盖帧校验/分段/噪声、默认禁发、五路轮询、超时/恢复/过期、
时间回绕及长时间静默；RS485测试通过HAL替身注入TC、UART错误与队列溢出。
测试不验证物理波形或声学测距，记录见 [超声波构建与测试](docs/build-ultrasonic-2026-12-08.txt)。

## 目录

- `f407_eide/`：STM32F407 的 EIDE 工程
- `p4c5_wifi_tcp/`：ESP32-P4 的 Wi-Fi、视频、自动发现及 CAN 综合工程
- `p4_espidf/`：ESP32-P4 的 ESP-IDF 工程，包含板载 CAN 驱动和应用入口
- `common/`：双 MCU 共用协议和数据结构
- `docs/`：引脚、构建、烧录和测试记录

## 阶段一验收

- [x] EIDE 识别项目，MCP 握手和项目读取成功。
- [x] 通过 MCP 完整重编译，生成 ELF / HEX / BIN。
- [x] CubeMX 重新生成保留自有代码及中文注释。
- [x] BSP / App 主机逻辑测试通过。
- [x] 电池采样 BSP、ADC CubeMX 配置、主机边界测试和 EIDE 构建通过。
- [ ] 实板核对电池模拟前端、采样时序与 VDDA，完成电压标定。
- [ ] 核对实板型号、电源、SWD 和 PE3 连接，完成 ST-LINK 烧录。
- [ ] 安装并验证调试器后停在 `main()`。
- [ ] PE3 灯闪烁，测得约 1 秒一个完整周期。

[环境与 MCP](docs/development-environment.md) ·
[依赖来源](docs/dependencies.md) ·
[CubeMX 工作流](docs/cubemx-workflow.md) ·
[编译记录](docs/build-2026-12-07.txt) ·
[上板验收](docs/f407-bring-up.md)

[电池采样接口与标定](docs/f407-battery.md) · [电池构建记录](docs/build-battery-2026-12-07.txt)

硬件连接、器件装配和引脚功能以最终实板和最新原理图为准。尚未上板验证的内容不能标记为完成。
