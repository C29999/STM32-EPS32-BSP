# STM32F407 BSP 阅读与使用说明

本目录维护板级驱动及接口注释。先读各模块 `Inc/*.h` 的调用约定，再读对应 `Src/*.c` 的实现。
GPIO、时钟和外设初始参数由 CubeMX 的 `.ioc` 与 `Core/` 管理；BSP 不重复配置这些资源。
这里描述当前软件实现，实板波形、设备响应和标定结果见各专项验收记录。

## 模块入口

| 模块 | 头文件 | 负责的工作 | 调用约束 |
| --- | --- | --- | --- |
| 板级启动 | [bsp_board.h](Inc/bsp_board.h) | 串联初始化，保存启动结果，提供毫秒计时 | `main` 完成全部 `MX_*_Init` 后调用一次 |
| 引脚与参数 | [board_pins.h](Inc/board_pins.h) | CubeMX 引脚别名、有效电平、电池分压参数、PWM 通道映射 | 修改引脚时同步 `.ioc`，不在这里初始化 GPIO |
| 心跳 LED | [bsp_led.h](Inc/bsp_led.h) | 逻辑亮灭与翻转 | 主循环单一控制者，闪烁周期由 App 调度 |
| 电池采样 | [bsp_battery.h](Inc/bsp_battery.h) | ADC1 原始读取、16 次平均及母线电压换算 | 主循环独占 ADC1；读取会有限阻塞 |
| CAN1 | [bsp_can.h](Inc/bsp_can.h) | 邮箱提交、64 帧接收队列、超时取消和诊断 | 主循环 API；HAL 回调经 `bsp_can_irq.h` 转发 |
| RS485 | [bsp_rs485.h](Inc/bsp_rs485.h) | USART3 字节收发、DE 切向、队列、恢复 | 一个总线所有者；HAL 回调经 `bsp_rs485_irq.h` 转发 |
| 超声波管理 | [bsp_ultrasonic.h](Inc/bsp_ultrasonic.h) | 五槽共享总线轮询、超时、样本有效性 | 默认停止；实际协议确认后配置并显式启动 |
| 超声波协议 | [bsp_ultrasonic_protocol.h](Inc/bsp_ultrasonic_protocol.h) | 纯 C 请求编码、CRC 和增量响应解析 | 无 HAL 依赖；每个流解析实例只有一个调用者 |
| 共用 PWM | [bsp_pwm.h](Inc/bsp_pwm.h) | 七路脉宽、参数校验、期限和故障锁存 | 独占 TIM1/TIM9/TIM3；普通 API 仅主循环 |
| 推进器 | [bsp_thruster.h](Inc/bsp_thruster.h) | 五路推进器枚举到 PWM 通道的映射 | 参数来自已确认的电调；不实现转速闭环或自动解锁 |
| 舵机 | [bsp_servo.h](Inc/bsp_servo.h) | 两路舵机枚举到 PWM 通道的映射 | 使用微秒脉宽；不默认角度范围或自动归中 |
| 故障诊断 | [bsp_diagnostics.h](Inc/bsp_diagnostics.h) | 复位原因、启动检查点、异常寄存器与停机 | 诊断快照在 RAM；故障入口关闭 PWM 后不返回 |

## 启动与周期服务

当前接入点在 [`Core/Src/main.c`](../Core/Src/main.c)：

1. C 运行时完成后，`bsp_diagnostics_boot_begin()` 保存复位标志。
2. `HAL_Init()`、`SystemClock_Config()` 完成时基与时钟初始化。
3. 依次初始化 GPIO、ADC1、CAN1、USART3、TIM1、TIM3、TIM9。
4. `bsp_board_init()` 建立 LED、PWM、电池、CAN、RS485 和超声波的软件状态。
5. `app_bringup_init()` 建立 App 调度状态，主循环持续调用 `app_bringup_process()`。

[`App/Src/app_bringup.c`](../App/Src/app_bringup.c) 已串联下面的服务，接入业务时不要另建重复的队列消费者：

| 已有调用链 | 每轮负责的工作 | 业务接入要求 |
| --- | --- | --- |
| `app_bringup_process → bsp_pwm_process` | 检查七路命令期限 | 合法 `set_pulse_us` 才续期；读取快照不续期 |
| `app_bringup_process → app_can_comm_process → bsp_can_process/receive` | 邮箱超时及 CAN 协议收包 | `app_can_comm` 是接收队列的唯一消费者，业务通过其接口接入 |
| `app_bringup_process → bsp_ultrasonic_process → bsp_rs485_process/receive` | 传输恢复、响应解析、轮询、过期 | 管理器占用总线期间，业务不要直接 send/receive/abort USART3 |
| App 定时读取电池 | 每 1000ms 进行一组采样 | 只有 `BSP_BATTERY_OK` 才发布新读数；失败保留的旧值需配合状态和时间戳判断 |
| App 心跳 | 每 500ms 翻转 LED | 不在 BSP 中插入延时 |

App 每轮最多采一次 ADC，单次轮询超时参数为 5ms，满 16 次再发布均值。同步接口 bsp_battery_read 仍在一次调用中采整组。CAN 启动失败后每隔 1 秒重试，重试期间 HAL 的模式切换也可能延迟本轮服务。
PWM 超时响应还可能等待下一个 PWM 更新事件。选择控制期限时须考虑这些延迟，不能仅凭 `process` 无等待就认为整轮主循环没有阻塞。

## 返回值与数据归属

| 接口 | 成功的含义 | 失败时的输出/后续处理 |
| --- | --- | --- |
| `bsp_battery_read/read_raw/convert_raw` | 本次结果已写入输出 | 输出保持原值；不能把旧数据当新读数 |
| `bsp_can_send` | 已提交硬件邮箱，输入可复用 | 不等于指定对端收到；应用送达用协议应答确认 |
| `bsp_can_receive` | 已取出一帧 | 非 OK 不改输出；不能忙等 EMPTY |
| `bsp_can_get_stats` | 已取得当前一致快照 | 空指针返回 INVALID_ARGUMENT；初始化前也可读 |
| `bsp_rs485_send` | 已复制请求并启动中断发送，输入可复用 | BUSY 留到后续调度；HAL 启动失败可能已丢弃旧接收队列 |
| `bsp_rs485_receive` | 已取出一个带 ISR 时间戳的字节 | false 不改输出；管理器使用期间不额外消费 |
| `bsp_ultrasonic_decode/stream_feed` | OK 为正常帧，EXCEPTION 为设备异常帧 | 其他结果不改 reply；MORE 不是测距成功，也不应延长响应期限 |
| `bsp_ultrasonic_get` | true 表示快照已复制 | 仍须检查 `valid`；false 保持输出原值 |
| `bsp_pwm_get_snapshot` 及两类执行器封装 | 参数合法就复制诊断快照 | NOT_READY/FAULT 仍可能写输出；只有 BAD_ARGUMENT 不改输出 |

传给 `configure` 的配置在成功时复制到模块内，不要求调用方永久保存原结构。
接收队列和统计快照是副本，不应通过修改副本尝试改变驱动状态。
所有带 `now` 的接口使用与 `HAL_GetTick()` 同源的 1ms 计数，不能混入秒、微秒或另一个起点的时钟。

## 重复调用和恢复

| 操作 | 当前实现行为 |
| --- | --- |
| 重复 `bsp_led_init` | 再次熄灯 |
| 重复 `bsp_battery_init` | 重新开始 1000ms 软件等待窗口 |
| CAN 成功后再次 `bsp_can_init` | 保留队列、统计和在途邮箱跟踪 |
| 重复 `bsp_rs485_init` | 中止旧传输，清队列和统计，重新开启接收；不要用于普通恢复 |
| 重复 `bsp_ultrasonic_init` | 停止旧事务，恢复全禁用候选配置，清样本与统计 |
| PWM 再次 `bsp_pwm_init` | 不重新尝试初始化；保留已有配置、输出或失败状态 |
| PWM 普通超时 | 锁存 FAILSAFE；先 `stop` 再 `start` 才能恢复 |
| PWM 紧急故障 | 锁存 FAULTED；不能通过 stop/configure/init 解除，须排查后复位 |

因此 `bsp_board_init()` 只用于启动，不能当作运行中“一键重启全部 BSP”的接口。
普通 API 由同一裸机主循环串行调用；短临界区用于保护与 ISR 的共享数据，不等于支持任意 RTOS 多任务并发。
IRQ 头文件只供 Core 的 HAL 回调转发。紧急停机和故障诊断的异常上下文约束以各自头文件为准。

## 阅读、修改与验证

注释分工：头文件说明输入、单位、输出、前提和副作用；源文件说明状态机、计算依据和关键分支。
新增外设时，依次核对 `.ioc` 资源、`board_pins.h` 映射、公开接口、启动与周期服务、HAL 回调，再扩展对应主机测试。
CubeMX 接入代码必须留在 USER CODE 区域；上游 HAL/CMSIS 文件不在本次注释维护范围。

在 `f407_eide` 目录运行现有测试：

```powershell
& '.\tests\run_host_tests.ps1' -Compiler 'D:\msys64\mingw64\bin\gcc.exe'
```

主机测试用 HAL 替身验证软件逻辑；EIDE 构建检查目标平台编译与链接。两者均不能代替实板烧录、波形、总线和执行器验证。

专项说明：[电池](../../docs/f407-battery.md) · [CAN](../../docs/f407-can.md) · [超声波](../../docs/f407-ultrasonic.md) · [PWM/执行器](../../docs/f407-pwm-actuators.md) · [上板步骤](../../docs/f407-bring-up.md)。
