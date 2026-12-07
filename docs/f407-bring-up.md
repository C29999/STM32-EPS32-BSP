# F407 最小系统上板记录

## 目标

验证 STM32F407 的下载、复位、启动、时钟和 PE3 心跳 LED。

## 记录模板

- 板卡版本：
- MCU 实际型号：
- 编译器版本：
- EIDE 版本：3.27.2
- CubeMX 版本：6.12.1
- 固件 Git 提交或 HEX SHA-256：
- ST-LINK 固件版本：
- 供电电压：
- 烧录结果：
- `main()` 断点结果：
- 启动阶段 / 故障码 / 复位原因：
- `g_board_clock_hz` / `uwTick`：
- PE3 波形/LED结果：
- 异常现象：
- 根因与修改：

## 状态

2026-12-07：HAL BSP、CubeMX 重新生成和软件构建验证完成，实板项目均待验证。

| 检查项 | 结果 |
| --- | --- |
| VS Code 打开真实 EIDE 工程 | 通过，`f407_bringup.code-workspace` |
| EIDE 版本 / 工程格式 | 3.27.2 / YAML 4.1 |
| 编译器 | GNU Arm Embedded Toolchain 10.3-2021.10，GCC 10.3.1 |
| MCP | `initialize`、`tools/list`、读取 Debug、修改编译选项、重载、重编译成功 |
| CubeMX | 6.12.1，CLI 重新生成 Core 并通过 USER CODE 与中文注释保留检查 |
| 主机测试 | LED / BSP、499/500 ms 边界、延迟轮询、tick 与计数回绕、重新初始化、故障记录均通过 |
| 构建 | 完整重编译，22 个 C 文件 + 1 个汇编文件，0 错误、0 警告 |
| 输出 | ELF / HEX / BIN / MAP，BIN 为 4800 字节 |
| Flash 使用量 | 4800 B / 512 KiB |
| RAM 链接预留 | 4200 B / 128 KiB，含 4096 B 栈预算，不代表实际运行栈峰值 |
| 向量表 | 位于 `0x08000000`；初始 SP 为 `0x20020000`，复位向量位于 Flash 且 Thumb 位为 1 |
| 烧录、断点、LED | 未执行 |

本次构建日志保存在 [build-2026-12-07.txt](build-2026-12-07.txt)，
[2026-12-04 记录](build-2026-12-04.txt) 保留为历史基线。

## 本次板级配置

硬件依据为仓库 `Hardware/reports/prototype-check-20261205/schematic.json` 中的设计快照：
U1 为 STM32F407VET6，PE3（第 2 脚）经 R642（1 kΩ）连接 D642 阳极，阴极接 GND，
因此高电平亮、低电平灭。Y101 / X1 标注 8 MHz，本次系统时钟使用 HSI 16 MHz，未开启 HSE。
这些是设计核对结果，装配状态和实板连线尚待确认。

CubeMX 配置 PE3 为推挽输出、无上下拉、低速、初始低电平；PA13 / PA14 保留 SWD。
SYSCLK、HCLK、PCLK1、PCLK2 当前均为 16 MHz，SysTick 提供 HAL 毫秒计时。

## 调试观察量

| 表达式 | 正常预期 / 用途 |
| --- | --- |
| `g_board_clock_hz` | 初始化后为 `16000000`；这是软件计算值，不能代替时钟实测 |
| `uwTick` | CPU 运行期间持续增加；停机断点会影响观察 |
| `g_heartbeat_count` | 每次 LED 翻转加 1，正常约每 500 ms 增加一次；不是秒计数 |
| `g_bsp_diagnostics.boot_stage` | 最终为 `BSP_BOOT_RUNNING`，表示已进入主循环前的阶段 |
| `g_bsp_diagnostics.fault_code` | 正常为 `BSP_FAULT_NONE` |
| `g_bsp_diagnostics.reset_csr` | main 开始时保存的 RCC CSR；保存后已清硬件复位标志，允许多个原因位同时置位 |

启动阶段依次为 `RESET → HAL_READY → CLOCK_READY → BOARD_READY → RUNNING`。
阶段只表示对应初始化函数已返回；尤其 `HAL_READY` 不能证明 SysTick 正常，仍须观察 `uwTick`。
当前固定 HAL 实现不传播部分 `HAL_InitTick()` 返回值，时基检查不能省略。

初始化错误、NMI、HardFault、MemManage、BusFault、UsageFault 和启用后的 HAL 参数断言
会进入 `bsp_fault_stop()`。它关闭可屏蔽中断，保存 IPSR 和 SCB 故障寄存器，停在循环中等待调试器。
`boot_stage` 保留最后完成阶段；断言额外保存文件和行号。当前 `.ioc` 未启用 `USE_FULL_ASSERT`。

故障快照位于 RAM，复位后清零，不是跨复位日志。`mmfar` / `bfar` 只有在 `cfsr` 中对应的
MMARVALID / BFARVALID 有效位为 1 时才有意义。严重栈或 RAM 损坏可能使快照不完整，
此时也需检查调试器中的寄存器和调用栈。

## 上板时依次完成

1. 核对 MCU 为 STM32F407VET6，电源和 SWD 接线按实板资料检查，BOOT0 处于 Flash 启动状态。
2. 用 ST-LINK / SWD 烧录本项目 HEX；项目下载速度预设 1000 kHz。
3. 在 `main()` 停住，经过复位原因记录、HAL、时钟、GPIO、BSP 和 App 初始化；观察启动阶段。
4. 继续运行，确认 `g_board_clock_hz` 为 `16000000`、`uwTick` 增长、故障码为 `BSP_FAULT_NONE`。
5. 确认 `g_heartbeat_count` 持续递增；D642 正常约亮 500 ms、灭 500 ms，完整周期约 1 秒。
   记录实测周期和偏差，测量时让 CPU 连续运行。
6. 重新上电和按复位键分别验证可独立启动，并记录复位原因。

主循环使用非阻塞心跳。若主循环长时间未执行，恢复后只翻转一次，并从当前时间重新计时，
不会快速补闪，因此心跳不用于精确累计运行时间。

## 定位入口

| 现象 | 检查方向 |
| --- | --- |
| 进入故障循环 | 先读取故障码、启动阶段和寄存器快照，再结合调用栈定位 |
| 已到 RUNNING，但 `uwTick` 不增长 | 检查 SysTick_Handler、HAL_IncTick、SysTick 配置和中断屏蔽状态 |
| `uwTick` 增长但心跳计数不变 | 检查主循环是否持续调用 `app_bringup_process()`，是否停在断点或其他代码中 |
| 心跳计数增长但 LED 无变化 | 测 PE3 波形，核对 GPIO 模式、LED 极性、R642 / D642 装配和焊接 |
| 周期异常 | 先排除断点和轮询阻塞，再核对时钟、HAL 时基和实测波形 |

调试插件、GDB server 与探针连接尚未验收。固件没有初始化电机、水泵、CAN 或 P4 视频功能。
