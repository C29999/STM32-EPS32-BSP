# 五路推进器与两路舵机 PWM BSP

2026-12-08。实现五路电调/推进器和两路舵机的板级输出接口。
已完成软件实现与测试，不包含实板输出、机械动作或电调解锁验证。

## 已核对的连接

依据工作区 Hardware/reports/prototype-check-20261205/schematic.json 的原生网表，
并核对同目录 connections.csv。MCU 实际位号 MCU1，设计位号 U1。

| BSP 编号 | MCU 引脚 | 定时器 | 网络 / 串联器件 | 接口 |
| --- | --- | --- | --- | --- |
| BSP_THRUSTER_1 | PE9 | TIM1 CH1 | PWM1 → R401 → PWM1_OUT | U20 |
| BSP_THRUSTER_2 | PE11 | TIM1 CH2 | PWM2 → R402 → PWM2_OUT | U21 |
| BSP_THRUSTER_3 | PE13 | TIM1 CH3 | PWM3 → R403 → PWM3_OUT | U22 |
| BSP_THRUSTER_4 | PE14 | TIM1 CH4 | PWM4 → R404 → PWM4_OUT | U23 |
| BSP_THRUSTER_5 | PE5 | TIM9 CH1 | PWM5 → R405 → PWM5_OUT | U24 |
| BSP_SERVO_1 | PA6 | TIM3 CH1 | SERVO1 → R407 → SERVO1_OUT | J407 |
| BSP_SERVO_2 | PA7 | TIM3 CH2 | SERVO2 → R408 → SERVO2_OUT | J408 |

U20～U24 的针序为 **1=GND、2=+5V、3=信号**；
J407/J408 为 **1=+5V_SERVO、2=GND、3=信号**，不能用同一线束脚序直接互换。
这些接口都是控制连接，不承载推进器电机功率。
R401～R405、R407/R408 标注 100Ω；舵机输出的 R409/R410 标注 100k 下拉。
这些阻值/装配在快照中仍有“候选，未冻结”属性，须结合实板核对。
GPIO 为 3.3V 域，是否满足外设高电平输入门限仍待设备确认。

## 默认行为与初始化

启动顺序：HAL / 系统时钟 / GPIO / ADC1 / CAN1 / USART3 →
MX_TIM1_Init / MX_TIM3_Init / MX_TIM9_Init → bsp_board_init → app_bringup_init。

系统时钟、ADC1、CAN1、USART3 与原有 NVIC 配置保持不变。
定时器时钟均为 16MHz，PSC=15，计数分辨率 1us；ARR=19999，周期 20000us（候选 50Hz）。
GPIO 为 AF 推挽、下拉、低速；PWM1 高有效、比较预装载开启。
频率是待设备确认的工程候选值，不能当作实物规格。

bsp_pwm_init 检查三个定时器的时钟、计数模式、PWM 模式和极性，然后在所有 CCR=0 时调用
HAL_TIM_PWM_Start。定时器持续计数，七路没有非零控制脉冲；软件状态均为 UNCONFIGURED。
初始化结果保存在 g_pwm_init_status。初始化失败不会开放部分输出，需排查后复位。

App 不包含默认电调/舵机设备配置，也不自动 start 或 set_pulse_us。
只有设备参数全部确认、configure 成功、start 成功后才有控制脉冲。
不会发出电调最大油门校准序列、默认中位或舵机扫角动作。

## 接口与状态

- bsp_thruster.h：五路推进器的 configure/start/set_pulse_us/stop/get_snapshot。
- bsp_servo.h：两路舵机的相同接口；只设置微秒脉宽，不臆测机械角度。
- bsp_pwm.h/.c：共用定时器适配、参数验证、逐路超时和紧急关闭。
- board_pins.h：集中保存每路定时器、通道和 CubeMX 引脚标签。

通道枚举值从 0 开始，名称尾号对应接口编号。不要直接传入“1 表示第1路”的整数假设。
所有普通接口只在主循环调用，禁止并发；不会使用 HAL_Delay、轮询等待、PWM 中断或 DMA。

状态流：UNCONFIGURED → configure → STOPPED → start → ACTIVE；
ACTIVE 超时 → FAILSAFE；主动 stop → STOPPED；紧急关闭 → FAULTED。
FAILSAFE 必须先 stop、再 start 才能恢复，不接受迟到命令自动重启。
紧急故障和初始化失败需复位；重复成功调用 init 不会清除配置或重启当前输出。

configure 接收 bsp_pwm_config_t，字段由调用者明确给出：

| 字段 | 约束和含义 |
| --- | --- |
| device_confirmed | 必须 true；声明已核对设备规格，不是软件自动识别 |
| period_us | 必须等于对应定时器实际周期 |
| min_pulse_us / max_pulse_us | 0 < min ≤ max < period，微秒，含端点 |
| safe_pulse_us | 启动时使用的已确认脉宽，位于 min～max |
| command_timeout_ms | 1～0x7fffffff；应用允许的命令更新期限 |
| failsafe | DISABLE 提交零脉宽；PULSE 提交 safe_pulse_us |

越界脉宽返回 OUT_OF_RANGE，保留上一目标，不静默截断，也不刷新超时期限。
configure 只能在未配置或停止状态调用，失败保留原配置。
同一 TIM 的多个通道频率相同；修改周期应调整 .ioc 后重新生成。
本层只接受 1MHz 的整数微秒计数，时钟不匹配返回 HW_CONFIG，不重配系统时钟。
TIM1 与 TIM9 未做相位同步，不提供五路同步输出承诺。

## 输出更新和失联处理

正常 start/set/stop 写 CCR 预装载，在下次更新事件生效，最长延迟一个 PWM 周期。
这样运行中的共享定时器无需重置，也避免中途启用通道产生短首脉冲。
stop 返回成功表示已提交零脉宽，不能理解为引脚在返回瞬间已经停止。
多路调用不保证跨定时器或跨更新边界的原子同步。

app_bringup_process 每轮优先调用 bsp_pwm_process，再服务 CAN、超声波和有限阻塞的电池采样。
超时按每路最近 start/合法 set 的时间计算；恒定目标也必须在控制意图仍有效时刷新。
应从真正的新控制帧或有效本地控制周期调用 set，**不能反复提交缓存旧帧来掩盖上游失联**。
驱动没有绑定电脑心跳或扩展 CAN 业务协议；电脑缺席不影响合法的双 MCU 控制来源。

超时动作最晚为期限到达后的主循环服务延迟，再加至多一个 PWM 周期。
需要结合电池同步采样的最坏时间选择期限；见 [电池采样说明](f407-battery.md)。
process 需要持续运行、tick 持续推进、两次调用间隔小于 2^31ms。
主循环卡死、CPU 被调试器暂停或关中断时，普通软件超时不能替代独立硬件保护。

bsp_pwm_emergency_stop 关闭七路比较预装载并立即写 CCR=0，允许截短当前脉冲，
不等待 HAL tick/定时器更新。已接入 bsp_fault_stop；定时器尚未就绪时只锁存故障。
可用于主循环、可屏蔽 ISR 或不返回的故障入口；不支持 NMI 调用后返回被打断的输出操作。
普通接口通过保存/恢复 PRIMASK 的短临界区防止可屏蔽 ISR 交错。
严重 RAM/总线损坏仍可能妨碍故障处理。调试暂停不会自动进入该函数。

停止脉冲、持续安全脉宽、断电与机械停止是不同结果；必须用真实电调/舵机验证失联响应。
PULSE 策略中的“安全”仅指调用者提供的设定，不替任意设备做安全保证。

## 调用示例

以下示例接收已经核实的参数，不在固件里猜测 1000/1500/2000us 或 50Hz 的通用适用性。

```c
#include "bsp_thruster.h"
#include "bsp_servo.h"

bsp_pwm_status_t start_thruster_1(const bsp_pwm_config_t *confirmed_config)
{
    bsp_pwm_status_t result =
        bsp_thruster_configure(BSP_THRUSTER_1, confirmed_config);
    if (result != BSP_PWM_OK) {
        return result;
    }
    return bsp_thruster_start(BSP_THRUSTER_1);
}

/* 在收到真正新控制命令后调用，必须检查返回值。 */
bsp_pwm_status_t command_thruster_1(uint32_t pulse_us)
{
    return bsp_thruster_set_pulse_us(BSP_THRUSTER_1, pulse_us);
}
```

舵机使用 bsp_servo_configure/start/set_pulse_us/stop/get_snapshot；
需要角度接口时，先补齐该型号脉宽到角度的实测标定关系。
get_snapshot 的 pulse_us 为已提交目标，不是实测脉宽，可能尚未装载到当前周期。

## 文件变更

新增 BSP/Inc 和 BSP/Src 中的 bsp_pwm、bsp_thruster、bsp_servo 六个文件；
CubeMX 生成 Core/Inc/tim.h 和 Core/Src/tim.c。
新增固定 HAL v1.8.6 的 tim/tim_ex 头文件和源文件四个，未修改上游实现。
新增 tests/test_pwm.c、tests/stubs/tim.h。

增量修改 board_pins、bsp_board、bsp_diagnostics、app_bringup 的头/源、主机 HAL 替身、
test_bringup 和 run_host_tests.ps1。更新 .ioc 和生成的 Core/main.h、HAL 模块开关、main.c；
自有 main/tim 注释只在 USER CODE 区。
更新 README、CubeMX 工作流、依赖记录和本说明；原有未提交内容保留。

## 验证与首板步骤

2026-12-08 全部八套主机测试通过（含原七套），另执行 CAN 初始化失败三个场景、
PWM 初始化失败七个场景、定时器配置拒绝九个场景及 APB 倍频、早期紧急关闭场景。
覆盖默认无脉冲、七路映射、共享通道互不重置、预装载、范围校验、期限边界、
迟到命令、单路持续更新与其他路超时、显式恢复、tick 回绕和紧急关闭。
HAL 替身不模拟真实总线、引脚电压或精确硬件传播延迟。

CubeMX 两次生成均通过 USER CODE 保留检查，第二次包含本轮新增 tim.c 中文 USER CODE。
EIDE 完整构建 43 个 C + 1 个汇编，0 错误、0 警告；
FLASH 23704B、RAM 8392B。证据见 [构建记录](build-pwm-2026-12-08.txt)。

首板按以下顺序推进：

1. 确认电调/舵机完整型号、3.3V 输入门限、供电和针序；确认电调 +5V/BEC 的方向，
   避免未核对就连接到板上 +5V。确认频率、启动/解锁、中位、脉宽范围及失联动作。
2. 先不接执行器，用示波器/逻辑分析仪检查上电、初始化、软件停止时七路无控制脉冲；
   检查候选频率、逐路脉宽及周期边界更新。
3. 先接单个确认规格的舵机/电调，使用受限脉宽验证 start、set、stop；
   电调的负载/水冷等要求按设备手册执行。
4. 测停止更新命令后的两种失联策略、迟到命令不自动恢复，以及故障入口的波形；
   验证零脉宽时设备是否真正停止/保持/进入保护。
5. 扩展到五路推进器和两路舵机，验证独立超时、共享定时器无互扰，
   同时运行 CAN、超声波和电池采样，测最坏服务延迟与供电稳定性。

尚未烧录、未进行物理波形/执行器动作验证；软件测试和构建结果不能写成实板联调通过。
