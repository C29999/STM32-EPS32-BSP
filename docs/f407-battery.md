# F407 电池电压采样 BSP

2026-12-07：已实现软件接口、CubeMX ADC 配置和 App 调试接入。板卡仍在打样，所有实板项目待验证。
本模块测量保护后母线 `BAT_SENSE_PROTECTED` 的电压，不计算剩余电量百分比，也不执行欠压保护动作。

## 硬件依据

以用户提供的「05 电池电量采样」截图和
`Hardware/reports/prototype-check-20261205/schematic.json` 的 `netlist` 为依据。
该网表同时保留当前位号和旧 DesignRef，以下按当前位号说明。

| 元件 / 网络 | 当前连接与标称值 | 软件含义 |
| --- | --- | --- |
| R11 + R10（旧 R301 + R307） | 68.1k + 68.1k，合计 136.2kΩ | 分压上臂 |
| R9（旧 R302） | BAT_DIV 至 GND，10kΩ | 分压下臂 |
| C18（旧 C301） | BAT_DIV 至 GND，100nF | 模拟滤波，稳定时间需上板核对 |
| U3（旧 U301） | TMUX1511，S1=BAT_DIV、D1=BAT_SW | 采样通路隔离开关 |
| U4（旧 U303） | TLV809EA29DBZR，RESET# 输出到 BAT_SENSE_EN | 自动使能开关，未接 MCU，不能编造 GPIO 使能接口 |
| R12 + R13（旧 R303 + R304） | BAT_SW 至 BAT_ADC，1k + 0Ω | 计入串联电阻 |
| R14（旧 R305） | BAT_ADC 至 GND，100kΩ | 会加载分压，必须计入换算 |
| MCU1.15（旧 U1.15） | PC0 / ADC123_IN10，网络 BAT_ADC | 本工程选择 ADC1 通道 10 |
| MCU1.21 / .22 | VREF+ / VDDA，均接 VDDA | 默认使用标称 3300mV；可传实测值 |

本地厂商手册核对：

- `Hardware/references/tlv803e.pdf`，SLVSES2J：第 3 页型号规则中 A 为 200ms 延时，
  第 9 页给出相应条件下 130/200/270ms 的最小/典型/最大值。
- `Hardware/references/tmux1511.pdf`，SCDS390B 第 22 页：SEL 高电平导通、低电平高阻。
- `Hardware/references/stm32f407vg.pdf`，DS8626 第 50 页：PC0 对应 ADC123_IN10。
- 本机 CubeMX 的 STM32F407V(E-G)Tx 数据库再次确认 PC0 的 ADC1_IN10 映射。

初始化后等待 1000ms 是当前软件策略，覆盖正常供电建立后的监控延时并留出余量。
MCU 没有 BAT_SENSE_EN 输入，软件无法确认开关真实就绪，也无法识别运行中的监控器再次关断。
零读数可能来自零输入、开关断开、连接故障等；`OK` 仅表示采集/换算流程成功，不代表模拟通路已自检。

## 电压换算

令上臂 `Rt=136200Ω`、下臂 `Rb=10000Ω`、串联电阻 `Rs=1000Ω`、输出下拉 `Rl=100000Ω`。
忽略开关导通电阻和漏电后：

```text
K = ((Rt + Rb) × (Rs + Rl) + Rt × Rb) / (Rb × Rl)
  = 16.1282

V_PC0 = raw × VREF / 4095
V_BAT_SENSE_PROTECTED = V_PC0 × K
```

仅使用 `(136.2k + 10k) / 10k = 14.62` 会漏掉 R14 的加载效应。
实现使用 64 位整数计算母线电压，最后才舍入到毫伏，避免先舍入引脚电压再放大。
16 次平均先舍入到一个 ADC 编码，因此不会声称提高了 ADC 本身的有效位数。

以下为理想电阻网络的计算值，用于核对方向，不是实板测量结果：

| 保护后母线电压 | PC0 电压（约） |
| --- | --- |
| 24V | 1.488V |
| 36V | 2.232V |
| 42V | 2.604V |

实际精度还取决于参考电压、阻值误差、ADC、开关、电源与布局。默认 3300mV 未经实测；
接口输出整数毫伏仅是单位。换算公式的数学量程不代表整板允许的输入电压范围。
采样点位于输入保护之后，不能通过加一个固定二极管压降恢复电池端电压。

## CubeMX 与初始化

`f407_bringup.ioc` 是配置来源，生成 `Core/Inc/adc.h`、`Core/Src/adc.c`，启用 HAL ADC 模块。

| 设置 | 当前值 |
| --- | --- |
| 通道 / 引脚标签 | ADC1_IN10 / PC0 / BAT_ADC |
| GPIO | 模拟输入、无上下拉，在 HAL_ADC_MspInit 中生成 |
| ADC 时钟 | PCLK2/4；当前 PCLK2=16MHz，ADC 时钟为 4MHz |
| 分辨率 / 对齐 | 12 位 / 右对齐 |
| 转换方式 | 软件触发、单通道、单次转换 |
| 采样时间 | 480 ADC 周期 |
| 扫描 / 连续 / DMA / ADC 中断 | 未启用 |

```text
HAL_Init -> SystemClock_Config -> MX_GPIO_Init -> MX_ADC1_Init
         -> bsp_board_init（内部初始化 LED 与电池软件状态）-> app_bringup_init
```

ADC1 当前由电池模块独占。其他模块不得直接调用 hadc1、切换通道或启动 DMA。
未来共享 ADC 时需统一调度与所有权，不能直接叠加到当前单通道实现。

## 接口与调用

完整中文说明见 [bsp_battery.h](../f407_eide/BSP/Inc/bsp_battery.h)。

| 接口 | 职责 |
| --- | --- |
| `bsp_battery_init()` | 记录初始化时刻；不重复初始化 GPIO/ADC，不阻塞等待 |
| `bsp_battery_read_raw(&raw)` | 一次同步转换，返回状态 |
| `bsp_battery_read(reference_mv, &sample)` | 16 次同步采样、平均、换算 |
| `bsp_battery_convert_raw(raw, reference_mv, &sample)` | 纯数值换算，不访问硬件，可离线使用 |

示例在主循环执行，`bsp_board_init` 已完成：

```c
bsp_battery_sample_t sample;
bsp_battery_status_t status =
    bsp_battery_read(BSP_BATTERY_DEFAULT_REFERENCE_MV, &sample);

if (status == BSP_BATTERY_OK) {
    /* sample.raw：平均编码；sample.adc_mv：PC0 电压；sample.bus_mv：保护后母线电压。 */
    /* 在此交给应用层显示、记录或发送。 */
}
/* NOT_READY：等待后再试；其他错误由应用层按状态处理，不能使用本次 sample。 */
```

参考电压参数接受 1800..3600mV，板上实际使用 VDDA，建议测量后传入。
转换在单次 5ms HAL 超时下进行，HAL 使用毫秒 tick 且超时比较为 `>`；
16 次采样最坏可等待约 96ms 加软件开销。HAL tick 停止时，此超时保证不成立。
这是一版适合低频电压观测的同步接口，不应放进硬实时控制环或中断。

所有失败都保持调用方输出参数不变；任何一个样本为 4095 时返回 `SATURATED`，整组作废。
超时会尝试停止 ADC；停止失败优先返回停止阶段错误。未能启动时不停止他人的转换。

## App 调试接入

App 每 1000ms 启动一组，每轮主循环最多采一个点。16 点齐全后发布均值，组内任一点失败即丢弃部分结果。心跳继续按 500ms 调度。调试器观察：

| 变量 | 含义 |
| --- | --- |
| `g_battery_status` | 最近一次尝试的结果；初始为 NOT_READY |
| `g_battery_sample.raw` | 最近成功的平均 ADC 编码 |
| `g_battery_sample.adc_mv` | 最近成功的 PC0 电压 |
| `g_battery_sample.bus_mv` | 最近成功的保护后母线电压 |
| `g_battery_sample.reference_mv` | 最近成功换算采用的参考电压 |
| `g_battery_sample_ms` | 最近成功完成时的 HAL tick |
| `g_battery_sample_count` | 成功次数，32 位自然回绕 |

读取失败时只更新状态，保留最近成功的数据与时间；消费数据时同时判断状态和新鲜度。
这些变量供调试器或当前主循环观察，volatile 结构体不提供跨任务/中断的一致快照保证。

## 验证与待办

主机测试由 `tests/run_host_tests.ps1` 统一执行：

- 现有心跳、计数、复位和异常记录回归；新增 App 电池周期、失败旧值和 tick 回绕检查。
- 实际 `bsp_battery.c` 配 HAL 替身：未初始化、1000ms 边界、跨回绕、就绪锁存与重新初始化。
- 4 个参考电压 × 4095 个非饱和编码，共 16380 个换算点，对照独立系数检查结果及单调性。
- 16 次平均、启动忙/错误、轮询超时/错误、停止失败、异常编码、单个饱和值和失败输出保护。

主机测试不验证 ADC 寄存器生效、电气连接、噪声、采样耗时或实际精度。
构建和 CubeMX 保留检查记录见 [电池构建记录](build-battery-2026-12-07.txt)。

到板后依次完成：

1. 核对 R9..R14、U3/U4 装配及 BAT_ADC 到 PC0 的连通性。
2. 测量 VDDA/VREF+，将实测参考电压用于换算。
3. 在整板允许的供电范围内设置至少三个测试点，同时测 BAT_SENSE_PROTECTED 和 BAT_ADC。
4. 记录启动时 BAT_SENSE_EN、BAT_ADC 和首次成功采样时刻，验证等待窗口。
5. 对照 `raw/adc_mv/bus_mv`，记录误差、波动、开关状态及温度，再决定是否需要增益/偏置标定。
6. 测量每组采样耗时及对心跳/其他任务的影响，验证断线、零输入和正常电源重启。

电量百分比、低电压阈值和保护策略需要另行确定电池化学体系、串数、负载及 BMS 信息。
