# CubeMX + EIDE 工作流

本工程基于 STM32 HAL，CubeMX 负责生成初始化代码，EIDE 负责编译、链接和输出固件。
2026-12-07 已验证 CubeMX 6.12.1 CLI 重新生成、USER CODE 保留和 EIDE 完整重编译。
GUI 完整工程生成和 Makefile 构建尚未验证。

## 修改配置并生成

1. 用 CubeMX 打开 [`f407_bringup.ioc`](../f407_eide/f407_bringup.ioc)。
2. 修改引脚、时钟或外设配置，保存 `.ioc`。保留 `Keep User Code` 和按外设生成 `.c/.h`
   的设置；当前 PE3 标签为 `LED_HEARTBEAT`，BSP 引用该标签。
3. 在 `f407_eide` 目录运行下面的脚本，替换为本机 CubeMX 安装路径。
4. 确认输出“Core 已更新，USER CODE 检查通过”，检查生成差异，再在 EIDE 完整重编译。
5. 若新增了外设，按下文补齐同版本 HAL 模块和 EIDE 配置，然后进行对应实板验证。

```powershell
& '.\tools\generate_cubemx.ps1' -CubeMxDirectory 'D:\Users\10503\AppData\Local\Programs\STM32CubeMX'
```

脚本也支持从其他目录调用，默认以脚本的上级目录为工程根目录；可用 `-ProjectDirectory`
指定另一个包含 `f407_bringup.ioc` 的工程目录。

## 生成与保留检查

[`generate_cubemx.ps1`](../f407_eide/tools/generate_cubemx.ps1) 使用 CubeMX 自带的 Java，
显式设置 `-Dfile.encoding=UTF-8`，防止 Windows 默认字符集损坏中文注释。

每次执行在 `build/cubemx/<时间戳-唯一后缀>/` 保存：

| 路径 | 内容 |
| --- | --- |
| `before/Core/` | 本次执行前的 Core 副本 |
| `before/f407_bringup.ioc` | 本次生成使用的配置快照，已包含此前在 GUI 保存的修改 |
| `generated/Core/` | 临时生成结果 |
| `generate.txt` | CLI 命令 |
| `cubemx.log` | CubeMX 原始输出 |

脚本加载正式 `.ioc`，对临时 Core 副本执行 `generate code`，确认成功后比较旧文件中的
所有非空 USER CODE 块，仅忽略换行风格和块首尾空白；不含 USER CODE 的文件要求哈希不变。
校验通过才把 Core/Inc 和 Core/Src 下的 `.c/.h/.s` 写回正式工程。
生成或校验失败时不会写回 Core，可在日志和临时副本中定位原因。

脚本不提供整组文件写回的原子事务；若复制阶段因磁盘或权限错误中断，可从 `before/Core`
恢复对应文件。USER CODE 检查只验证代码保留，不能证明新配置在硬件上正确。

## 文件归属

| 位置 | 修改方式 |
| --- | --- |
| `.ioc` | 配置引脚、时钟、外设及代码生成选项 |
| `Core/Src/main.c` | USER CODE 内接入 BSP / App；`SystemClock_Config` 由 CubeMX 生成 |
| `Core/Src/gpio.c`、MSP、中断文件 | 初始化由 CubeMX 维护；自有回调和异常处理放在 USER CODE 内 |
| `Core/Inc/stm32f4xx_hal_conf.h` | 由 CubeMX 生成，生成后核对模块使能和频率宏 |
| `BSP/Inc`、`BSP/Src` | 板级引脚、LED、电池、CAN、时基、诊断；头文件提供中文文件说明和接口注释 |
| `App/Inc`、`App/Src` | 功能流程和非阻塞轮询 |
| `Drivers/`、`Startup/`、`Linker/`、`.eide/` | 本脚本不更新，分别维护固定依赖、内存布局及 EIDE 构建配置 |

GPIO 模式由 `MX_GPIO_Init()` 设置，BSP 初始化在它之后执行。`board_pins.h` 复用
`main.h` 中的 `LED_HEARTBEAT_Pin` / `LED_HEARTBEAT_GPIO_Port`，修改标签时同步修改对应引用。
自有接入代码只写在 USER CODE 块内；块外的生成代码应通过修改 `.ioc` 更新，否则下次生成可能被覆盖。

电池新增 PC0 / BAT_ADC / ADC1_IN10，GPIO 模拟模式在 `adc.c` 的 MSP 初始化中生成。
启动顺序为 `MX_GPIO_Init → MX_ADC1_Init → MX_CAN1_Init → MX_USART3_UART_Init → bsp_board_init`；BSP使用已初始化的句柄。
ADC 为 12 位、单次软件触发、PCLK2/4、480 周期采样，无 DMA/中断。
ADC 的 USER CODE 中文说明也纳入保留检查，详见 [电池采样](f407-battery.md)。

CAN1新增PD0/PD1 AF9以及TX/RX0/SCE中断，抢占优先级均为6；`can.c` USER CODE转发八个HAL回调。
`.ioc`使用HSE8MHz、PLL M8/N192/P6、AHB/2，PCLK1仍为16MHz；CAN预分频2、BS1=13、BS2=2、SJW=1。
重新生成后核对 `HAL_CAN_MODULE_ENABLED`、`HSE_VALUE=8000000`、中断与回调；
自动重发开启、ABOM开启；BSP主循环服务对超时邮箱请求取消。过滤器和RX队列由BSP管理，
三端协议放在common，F407适配在App，详见 [三节点协议](can-protocol.md)。
EIDE已通过MCP加入`../common`源目录和包含路径；重新生成不会修改这份共用代码。

2026-12-08新增USART3：PD8/PD9 AF7、PD10输出且初始低电平，9600/8N1为候选串口配置。
USART3中断优先级6，`usart.c` USER CODE按实例转发RX/TC/错误回调；BSP默认只接收。
`.ioc` 的过采样值为 `USART3.OverSampling=UART_OVERSAMPLING_16`，生成后核对该HAL宏与模块使能。
本轮已实际执行上述生成脚本，保留检查通过并完成EIDE完整构建；时钟、ADC1及CAN1配置未改动。
UART驱动从同一固定HAL提交补齐，详见 [超声波BSP](f407-ultrasonic.md)。

2026-12-08 增加 TIM1 CH1～4（PE9/11/13/14）、TIM9 CH1（PE5）和 TIM3 CH1～2（PA6/7）。
PSC=15、ARR=19999、PWM1高有效、比较预装载，候选50Hz；初始Pulse=0，GPIO下拉。
初始化顺序在USART3之后、bsp_board_init之前；不新增定时器中断/DMA、不改变系统时钟。
实际生成两次并通过非空USER CODE保留检查；新增固定HAL的tim/tim_ex，EIDE自动收集。
bsp_pwm_init启动零比较值输出，设备确认后才通过BSP显式启用非零脉宽。
接口及失联策略见 [PWM执行器](f407-pwm-actuators.md)，验证证据见 [构建日志](build-pwm-2026-12-08.txt)。

## 新增外设

先核对原理图与引脚用途，再在 `.ioc` 配置外设。生成后从项目固定的 HAL 提交补齐所需
头文件和源文件，在 EIDE 工程中核对新增的 Core / HAL 源文件与包含路径，并检查
`stm32f4xx_hal_conf.h` 模块开关。脚本不会自动下载 HAL 或修改 EIDE 配置。

板级操作封装到 `bsp_<外设>.h/.c`，由 App 调用；中断或 HAL 回调在 USER CODE 内转发。
涉及新增超时、状态机或边界逻辑时扩展主机测试，硬件通路仍需单独上板验证。

EIDE 打开工程期间，通过界面或 MCP 更新路径和选项；不要依赖“手改 YAML 后重载”保留修改。
修改源码后执行完整重编译，输出位于 `build/Debug/`。

## 版本和当前验证边界

`.ioc` 选择 `STM32Cube FW_F4 V1.28.1`；项目实际编译的 HAL 固定为 `v1.8.6`，
详见 [依赖记录](dependencies.md)。本机未安装完整 F4 固件包，本次 CLI 生成只更新 Core，
已通过实际重编译验证当前 HSE/PLL + GPIO + ADC1 + CAN1 配置。新增外设或升级 CubeMX 后需要重新检查
生成结果与固定 HAL 的兼容性。

`.ioc` 中 `TargetToolchain=Makefile` 是 CubeMX 配置选项；本项目已验收的构建入口是 EIDE。
若要验证 GUI 的 Generate Code 或使用完整固件包生成独立工程，先输出到另一个目录并审查
差异，当前脚本的保留检查不覆盖这种生成方式。

上板步骤与观察量见 [F407 bring-up](f407-bring-up.md)。
