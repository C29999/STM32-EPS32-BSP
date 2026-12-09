# 依赖与来源

本项目保存了阶段一需要的上游源码子集，未改写第三方实现。
芯片型号来自本仓库的硬件设计资料，尚未以实物丝印确认。

| 组件 | 固定版本 / 提交 | 工程位置 |
| --- | --- | --- |
| ARM CMSIS Core | CMSIS_5 `5.9.0` / `2b7495b8535bdcb306dac29b9ded4cfb679d7e5c` | `f407_eide/Drivers/CMSIS/Include` |
| ST CMSIS Device F4 | `v2.6.12` / `8c79dcf2f1d866d139a5d66240083ae6194b6dd1` | `Drivers/CMSIS/Device/ST/STM32F4xx` |
| ST STM32F4 HAL | `v1.8.6` / `6ef30cf0ef6cc29ad518f37b9e6de89b6b815f90` | `Drivers/STM32F4xx_HAL_Driver` |
| GNU Arm Embedded Toolchain | `10.3-2021.10`，GCC `10.3.1 20210824` | 用户目录 `.eide/tools/gcc_arm_10.3_2021.10`，不纳入 Git |
| EIDE | 本机 `3.27.2` | VS Code 扩展 `cl.eide` |
| STM32CubeMX | 本机 `6.12.1`，数据库 `DB.6.0.121` | 本机安装；配置保存于 `f407_eide/f407_bringup.ioc` |

ST 的 `startup_stm32f407xx.s` 和 `system_stm32f4xx.c` 分别复制到 `Startup/` 和 `Core/Src/`，
保留原始内容，许可证随 ST CMSIS Device 一并保存在工程内。
HAL 配置文件 `Core/Inc/stm32f4xx_hal_conf.h` 当前由 CubeMX 根据 `.ioc` 生成；
板级代码、App、生成检查脚本和链接脚本由此工程维护。

## CubeMX 模板与实际库版本

`.ioc` 的 `ProjectManager.FirmwarePackage` 为 `STM32Cube FW_F4 V1.28.1`，它是生成配置中的
包选择标记，不等于当前工程已换用该包内的全部驱动。本工程实际编译的 HAL 仍固定为上表
`v1.8.6` 提交，CMSIS 也保持固定版本。版本升级需要单独审查，不能只修改 `.ioc` 标记后宣称完成。

2026-12-07 在本机没有完整 F4 固件包的情况下，已实际通过 CubeMX 6.12.1 CLI `generate code`
重新生成 Core、检查自有代码保留并完成 EIDE 重编译。GUI 完整工程生成、库复制和 Makefile
构建尚未验证。日常使用项目的 [生成脚本](../f407_eide/tools/generate_cubemx.ps1)，
流程见 [CubeMX 工作流](cubemx-workflow.md)。

本次按 CubeMX 生成的 HAL 配置，从同一固定提交补齐以下六个文件，未修改上游实现：

- `Inc/stm32f4xx_hal_dma.h`、`Src/stm32f4xx_hal_dma.c`
- `Inc/stm32f4xx_hal_dma_ex.h`、`Src/stm32f4xx_hal_dma_ex.c`
- `Inc/stm32f4xx_hal_exti.h`、`Src/stm32f4xx_hal_exti.c`

构建启用 GPIO、RCC、PWR、FLASH、CORTEX、DMA、EXTI 模块；编译 DMA / EXTI 模块不代表
已经配置了板上的 DMA 传输或外部中断应用。已有 36 个供应商源文件 / 头文件 / 启动文件的
修改前后 SHA-256 均一致，新增六个文件也与固定提交的本地源码副本一致。

## 原始来源

### 2026-12-07 电池 ADC 增补

从同一固定提交的本地原始源码副本 `tmp/hal-f4/STMicroelectronics-stm32f4xx-hal-driver-6ef30cf`
补齐 ADC 模块，未修改第三方实现。`stm32f4xx_hal_adc.h` 自身依赖 LL ADC 头文件，
因此一并加入该头文件；BSP 对外和采集实现仍使用 HAL API，没有另行加入 LL ADC 源文件。

| 文件（相对 HAL 驱动目录） | SHA-256 |
| --- | --- |
| `Inc/stm32f4xx_hal_adc.h` | `d1be882b4bef7d53646e85e3d1783b47e7880647ee8a1436da58d652c803b12f` |
| `Inc/stm32f4xx_hal_adc_ex.h` | `c7da815c495df4b6d5e0764af990c1ae8df871fdd9e7f6e49416e931d40b3a0f` |
| `Inc/stm32f4xx_ll_adc.h` | `fabfc9706709a9997e96d87aee25356b3ca84021668a915ad816ba42e1babadc` |
| `Src/stm32f4xx_hal_adc.c` | `4f7ea0c32a5c1500f27eaa77876fb7bb3c982d0845a1f15286aeb3dd5be67468` |
| `Src/stm32f4xx_hal_adc_ex.c` | `54378229ed51c2b3e4665983bc0e9a644eca93a7838f622f7234710071967965` |

CubeMX 生成的 HAL 配置现已启用 `HAL_ADC_MODULE_ENABLED`，EIDE 源目录自动收集新增 `.c`。
当前 ADC 配置为单通道轮询，不使用 ADC DMA 或中断。已进入本次完整构建与主机测试范围。

### 2026-12-07 CAN 增补

从上述固定HAL v1.8.6提交的本地原始副本补齐非Legacy的CAN驱动，文件逐字节一致：

| 文件（相对HAL驱动目录） | SHA-256 |
| --- | --- |
| `Inc/stm32f4xx_hal_can.h` | `96d0992786c833703f7b165bb0d05be87c48cf5667bb437c6e72812409c74e56` |
| `Src/stm32f4xx_hal_can.c` | `306376efc392862121c3f656948c308b3e98cf0ec6df8f5b8194fcdd487c0a2c` |

CubeMX已生成 `HAL_CAN_MODULE_ENABLED`，EIDE自动收集CAN Core/HAL/BSP/App新增源文件。
本次未新增电脑端Python库、USB驱动或第三方CAN工具；模块实际固件/软件兼容性尚未验证。

### 2026-12-08 UART 增补

从同一固定 HAL v1.8.6 / `6ef30cf0ef6cc29ad518f37b9e6de89b6b815f90` 本地副本
补齐 UART 驱动，复制后 SHA-256 与来源一致，未修改上游实现：

| 文件（相对HAL驱动目录） | SHA-256 |
| --- | --- |
| `Inc/stm32f4xx_hal_uart.h` | `42528bc9caa6e2fe96b7e6d7b3fcdf35d8d85ae38d33195a233e18a072f157a1` |
| `Src/stm32f4xx_hal_uart.c` | `a74ed3a9a13a4fcbaada9e6f88f7d4fcabe2a75852a6ce4c09f8d4314a2e851a` |

CubeMX启用 `HAL_UART_MODULE_ENABLED`，EIDE自动收集Core/HAL/BSP新增源文件。
USART3使用IT收发；核对该固定HAL的 `UART_EndTransmit_IT` 由TC中断调用完成回调。
不使用UART DMA，未引入SoftwareSerial、FlexiTimer2或其他Arduino库。

### 2026-12-08 TIM 增补

从同一固定 HAL v1.8.6 提交补齐 TIM/TIMEx，逐字节与本地上游副本一致，未修改供应商实现。

| 文件 | SHA-256 |
| --- | --- |
| Inc/stm32f4xx_hal_tim.h | b0ad0b85dfb1b8e3c0840527bbb647828be531af46448c3159908d99fedd5b8a |
| Inc/stm32f4xx_hal_tim_ex.h | aa6695d64677e8a7b46d719da3d81049290f42383c17e76271605bc68143fd1e |
| Src/stm32f4xx_hal_tim.c | 0971e61dbfb3f4dec786c6c42ba447917df22167240aac64608bbdc084065faa |
| Src/stm32f4xx_hal_tim_ex.c | b1d820d3bfe9a5a703e7c45ce6c02736c9aeb751f4df0585c8e149e252959ffe |

CubeMX 启用 HAL_TIM_MODULE_ENABLED，TIM1/3/9 由 Core/tim.c 初始化；BSP 使用 HAL PWM API与寄存器宏。
采用比较预装载和零脉宽常开方式，不配置 TIM 中断或 DMA。

### 上游地址

- CMSIS Core：`https://github.com/ARM-software/CMSIS_5/tree/5.9.0`
- ST Device：`https://github.com/STMicroelectronics/cmsis-device-f4/tree/8c79dcf2f1d866d139a5d66240083ae6194b6dd1`
- ST HAL：`https://github.com/STMicroelectronics/stm32f4xx-hal-driver/tree/6ef30cf0ef6cc29ad518f37b9e6de89b6b815f90`
- EIDE 工具索引：`https://github.com/github0null/eide_default_external_tools_index`
- GCC 压缩包：该索引中的 `gcc_arm_v10`，下载地址 `https://clcl.site/resources/gcc_for_arm/gcc-arm-none-eabi-10.3-2021.10.7z`

GCC 采用 EIDE 作者索引提供的镜像包；该包 SHA-256 本次记录为
`0bf2cebba2ffe3368cafc8437274d2f13ac6bd11890ca2c53b912a5e4202faf6`。
这是下载文件的复现校验值，不作为 Arm 官方签名声明。

## 修改约定

扩展驱动时，在 CubeMX 配置引脚、时钟和外设，在 `BSP/` 包装板级接口，在 `App/` 编排功能。
Core 中的自有调用和回调只放在 USER CODE 块。新增 HAL 模块从同一固定提交补齐源码和头文件，
同步核对 EIDE 源文件列表、包含路径以及 CubeMX 生成的 `stm32f4xx_hal_conf.h`。
升级供应商版本时应单独记录版本差异，再进行编译和上板回归。
