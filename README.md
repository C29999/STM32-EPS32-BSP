# Dual MCU Board Firmware

目标：为自研 STM32F407 + ESP32-P4C5 双 MCU 主板建立可复现的 BSP、驱动、RTOS 和通信工程。

## 当前阶段：HAL BSP 与 CubeMX 集成已通过软件验证

2026-12-07 已完成 BSP 分层和中文接口注释，通过 CubeMX 重新生成及 USER CODE 保留检查、
主机逻辑测试，以及 EIDE 完整重编译（22 个 C 文件 + 1 个汇编文件，0 错误、0 警告）。
ELF、HEX、BIN、MAP 均已生成；尚未执行实板烧录、断点或 LED 验证。

当前配置为设计资料中的 STM32F407VET6、512 KiB Flash、128 KiB 普通 SRAM；
64 KiB CCM 暂不使用。固件使用内部 HSI 16 MHz，PE3 / D642 高电平亮，正常轮询时每 500 ms
翻转一次。设计资料中的外部晶振为 8 MHz，目前未启用；型号、装配和连接仍需上板确认。

## 打开和编译

在 VS Code 中打开 [`f407_bringup.code-workspace`](f407_eide/f407_bringup.code-workspace)，
不要只打开上级空目录。当前本机已打开这个工作区。

1. 在 EIDE 工程树确认 `f407_bringup` / `Debug`。
2. 点击 EIDE 的“编译”，或按 `Ctrl+Shift+B` 运行默认任务 `EIDE: Build F407`。
3. 检查 `f407_eide/build/Debug/f407_bringup.elf`、`.hex`、`.bin`。

本机工具链为 GNU Arm Embedded Toolchain **10.3-2021.10**，放在
`C:/Users/10503/.eide/tools/gcc_arm_10.3_2021.10`。
工作区使用 `${userHome}` 表达路径；其他电脑安装同版本并调整 EIDE 的工具链路径即可。
CMSIS、HAL 和启动文件的所需源码已随项目保存，日常编译不需要联网下载。

## CubeMX 配置与重新生成

用 CubeMX 打开 [`f407_bringup.ioc`](f407_eide/f407_bringup.ioc)，修改配置并保存。
在 `f407_eide` 目录运行：

```powershell
& '.\tools\generate_cubemx.ps1' -CubeMxDirectory 'D:\Users\10503\AppData\Local\Programs\STM32CubeMX'
```

其他电脑替换为自己的 CubeMX 安装路径。脚本先备份、在临时目录生成并检查 USER CODE，
通过后更新 Core，再使用 EIDE 完整重编译。已验证 CubeMX 6.12.1 的这条 CLI 流程；
GUI 完整工程生成和 Makefile 构建尚未验证，详见 [CubeMX 工作流](docs/cubemx-workflow.md)。

## 代码分层与接口

从 [`main.c`](f407_eide/Core/Src/main.c) 开始，沿调用关系阅读：

`Reset_Handler → SystemInit → main → 复位原因记录 → HAL_Init → SystemClock_Config → MX_GPIO_Init → bsp_board_init → app_bringup_init`

主循环调用 `app_bringup_process()`，通过 HAL tick 判断心跳到期，不使用阻塞延时。

| 层 / 文件 | 职责与接口 |
| --- | --- |
| `Core/` | CubeMX 维护时钟、GPIO、MSP 和中断；自有接入代码放在 USER CODE 块 |
| `BSP/Inc/board_pins.h` | 复用 CubeMX 的 LED 引脚标签，定义板级有效电平 |
| `BSP/Inc/bsp_led.h` | `bsp_led_init/set/toggle`，通过 HAL 操作 LED |
| `BSP/Inc/bsp_board.h` | `bsp_board_init/millis`，记录系统时钟并提供毫秒时间 |
| `BSP/Inc/bsp_diagnostics.h` | 记录启动阶段、复位原因、异常寄存器和断言位置 |
| `App/Inc/app_bringup.h` | `app_bringup_init/process`，管理 500 ms 心跳与翻转计数 |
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

## 目录

- `f407_eide/`：STM32F407 的 EIDE 工程
- `p4_espidf/`：ESP32-P4 的 ESP-IDF 工程，后续建立
- `common/`：双 MCU 共用协议和数据结构
- `docs/`：引脚、构建、烧录和测试记录

## 阶段一验收

- [x] EIDE 识别项目，MCP 握手和项目读取成功。
- [x] 通过 MCP 完整重编译，生成 ELF / HEX / BIN。
- [x] CubeMX 重新生成保留自有代码及中文注释。
- [x] BSP / App 主机逻辑测试通过。
- [ ] 核对实板型号、电源、SWD 和 PE3 连接，完成 ST-LINK 烧录。
- [ ] 安装并验证调试器后停在 `main()`。
- [ ] PE3 灯闪烁，测得约 1 秒一个完整周期。

[环境与 MCP](docs/development-environment.md) ·
[依赖来源](docs/dependencies.md) ·
[CubeMX 工作流](docs/cubemx-workflow.md) ·
[编译记录](docs/build-2026-12-07.txt) ·
[上板验收](docs/f407-bring-up.md)

硬件连接、器件装配和引脚功能以最终实板和最新原理图为准。尚未上板验证的内容不能标记为完成。
