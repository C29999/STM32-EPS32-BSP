# F407 最小系统上板记录

## 目标

验证STM32F407的下载、复位、启动、时钟、PE3心跳、PC0电池采样以及CAN1/电脑USB-CAN通信。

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
- VDDA / BAT_SENSE_PROTECTED / BAT_ADC 实测值：
- 电池采样状态 / 原始值 / 换算值 / 误差 / 耗时：
- USB-CAN型号 / 固件 / 电脑驱动软件 / 终端电阻：
- CAN初始化结果 / 0x610/620心跳 / 0x231→0x313探测 / 拔除主机 / 收发错误及丢帧：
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
| 电池主机测试 | 16380 个换算点、平均、等待/回绕、HAL 错误/清理、饱和、输出保护和 App 调度通过 |
| CAN主机测试 | 收发边界、队列/溢出、PRIMASK、错误及bus-off状态、初始化失败路径通过 |
| CAN App/网络测试 | 三节点寻址、主机缺席/拔除/重连、PING事务、业务队列和邮箱取消通过 |
| 构建 | 完整重编译，32个C文件 + 1个汇编文件，0错误、0警告 |
| 输出 | ELF / HEX / BIN / MAP，CAN版本BIN为13376字节 |
| Flash 使用量 | 13376 B / 512 KiB |
| RAM 链接预留 | 6344 B / 128 KiB，含4096 B栈预算，不代表实际运行栈峰值 |
| 向量表 | 位于 `0x08000000`；初始 SP 为 `0x20020000`，复位向量位于 Flash 且 Thumb 位为 1 |
| 烧录、断点、LED | 未执行 |
| 电池实板时序与标定 | 未执行，板卡仍在打样 |
| HSE启动 / USB-CAN联调 / 满载与bus-off恢复 | 未执行，模块实物固件及驱动待核对 |

最新日志为 [build-can-network-2026-12-07.txt](build-can-network-2026-12-07.txt)。
[单板CAN记录](build-can-2026-12-07.txt)保留为历史。
电池版本日志保存在 [build-battery-2026-12-07.txt](build-battery-2026-12-07.txt)，
[此前 HAL BSP 记录](build-2026-12-07.txt) 和 [2026-12-04 记录](build-2026-12-04.txt) 保留为历史基线。

## 本次板级配置

硬件依据为仓库 `Hardware/reports/prototype-check-20261205/schematic.json` 中的设计快照：
U1 为 STM32F407VET6，PE3（第 2 脚）经 R642（1 kΩ）连接 D642 阳极，阴极接 GND，
因此高电平亮、低电平灭。Y101 / X1标注8MHz，CAN版本已启用HSE，经PLL M8/N192/P6得SYSCLK32MHz。
这些是设计核对结果，装配状态和实板连线尚待确认。

CubeMX 配置 PE3 为推挽输出、无上下拉、低速、初始低电平；PA13 / PA14 保留 SWD。
AHB再/2，HCLK/PCLK1/PCLK2均为16MHz，SysTick提供HAL毫秒计时；HSE失败进入现有故障入口。
PC0 / BAT_ADC 使用 ADC1 通道 10，12 位右对齐、PCLK2/4、480 周期采样，软件单次触发。
电池前端与换算模型详见 [电池采样说明](f407-battery.md)。
CAN1使用PD0/PD1 AF9、500k、正常模式，中断接收队列与测试协议见 [CAN联调](f407-can.md)。

## 调试观察量

| 表达式 | 正常预期 / 用途 |
| --- | --- |
| `g_board_clock_hz` | 初始化后为 `16000000`；这是软件计算值，不能代替时钟实测 |
| `uwTick` | CPU 运行期间持续增加；停机断点会影响观察 |
| `g_heartbeat_count` | 每次 LED 翻转加 1，正常约每 500 ms 增加一次；不是秒计数 |
| `g_bsp_diagnostics.boot_stage` | 最终为 `BSP_BOOT_RUNNING`，表示已进入主循环前的阶段 |
| `g_bsp_diagnostics.fault_code` | 正常为 `BSP_FAULT_NONE` |
| `g_bsp_diagnostics.reset_csr` | main 开始时保存的 RCC CSR；保存后已清硬件复位标志，允许多个原因位同时置位 |
| `g_battery_status` | 最近一次电池读取状态；初始 NOT_READY，成功为 BSP_BATTERY_OK |
| `g_battery_sample.raw / adc_mv / bus_mv` | 最近成功的平均编码、PC0 毫伏数、保护后母线毫伏数 |
| `g_battery_sample_ms / g_battery_sample_count` | 最近成功时刻与次数；失败时保留，需结合状态判断数据新鲜度 |
| `g_can_init_status` | BSP_CAN_OK表示过滤器、CAN启动及通知配置完成，不保证连通 |
| `g_can_stats` | 收发提交/完成、错误/队列丢帧计数及每轮采集的ESR状态 |
| `g_can_link_stats` / `g_can_peers[2/3]` | ESP32和主机独立在线状态、PING应答/超时、链路提交/拒绝 |
| `g_app_can_comm` | F407协议入口处理、业务消息接收/丢弃和最近提交状态 |

启动阶段依次为 `RESET → HAL_READY → CLOCK_READY → BOARD_READY → RUNNING`。
阶段只表示对应初始化函数已返回；`HAL_READY`不能证明SysTick正常，仍须观察uwTick；
`RUNNING`不能代替CAN初始化结果，须单独检查g_can_init_status。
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
3. 在main停住，经过复位原因记录、HAL、HSE/PLL、GPIO、ADC1、CAN1、BSP和App初始化；观察启动阶段。
4. 继续运行，确认 `g_board_clock_hz` 为 `16000000`、`uwTick` 增长、故障码为 `BSP_FAULT_NONE`。
5. 确认 `g_heartbeat_count` 持续递增；D642 正常约亮 500 ms、灭 500 ms，完整周期约 1 秒。
   记录实测周期和偏差，测量时让 CPU 连续运行。
6. 重新上电和按复位键分别验证可独立启动，并记录复位原因。
7. 按 [电池到板验收](f407-battery.md) 核对模拟前端、测量 VDDA、验证原始值与母线电压并记录误差。
8. 按 [CAN到板验收](f407-can.md) 核对USB-CAN固件/驱动与终端，验证500k心跳、定向PING/PONG、主机拔除后的双MCU通信与错误恢复。

主循环使用非阻塞心跳。若主循环长时间未执行，恢复后只翻转一次，并从当前时间重新计时，
不会快速补闪，因此心跳不用于精确累计运行时间。
电池采样由主循环每 1000ms 发起一组，转换期间有限阻塞；需要实测它对其他任务的影响。

## 定位入口

| 现象 | 检查方向 |
| --- | --- |
| 进入故障循环 | 先读取故障码、启动阶段和寄存器快照，再结合调用栈定位 |
| 已到 RUNNING，但 `uwTick` 不增长 | 检查 SysTick_Handler、HAL_IncTick、SysTick 配置和中断屏蔽状态 |
| `uwTick` 增长但心跳计数不变 | 检查主循环是否持续调用 `app_bringup_process()`，是否停在断点或其他代码中 |
| 心跳计数增长但 LED 无变化 | 测 PE3 波形，核对 GPIO 模式、LED 极性、R642 / D642 装配和焊接 |
| 周期异常 | 先排除断点和轮询阻塞，再核对时钟、HAL 时基和实测波形 |

调试插件、GDB server 与探针连接尚未验收。固件没有初始化电机、水泵、CAN 或 P4 视频功能。
