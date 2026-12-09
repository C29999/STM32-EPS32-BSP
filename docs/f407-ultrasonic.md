# F407 五路共享总线超声波 BSP

2026-12-08：已完成软件接入、主机测试、CubeMX 再生成保留检查和 EIDE 完整构建。
板卡仍在打样，尚未烧录或验证真实 RS485 收发、探头测距和声学串扰。

## 硬件依据与默认状态

依据 `Hardware/reports/prototype-check-20261205/schematic.json` 的快照：

| 资源 | 用途 |
| --- | --- |
| PD8 / USART3_TX / USONIC_TX | MAX3485 发送数据 |
| PD9 / USART3_RX / USONIC_RX | MAX3485 接收数据 |
| PD10 / USONIC_DE | U42 的 DE 和 /RE 共用控制；高发送、低接收 |
| U37～U41 | 同一条 RS485 总线的五个接口；1=A、2=B、3=GND，无探头供电脚 |

`.ioc` 生成 USART3 9600/8N1、PD8/PD9 AF7、USART3 中断优先级6和 PD10 初始低电平。
串口参数只是候选值。已有 HSE/PLL、ADC1、CAN1 配置保持不变。
初始化链为 GPIO → ADC1 → CAN1 → USART3 → `bsp_board_init` → `app_bringup_init`。

板级初始化只开启 RS485 接收，建立停止状态的超声波管理器；App 持续调用
`bsp_ultrasonic_process(now)` 处理接收队列和错误恢复，**不调用 start**。
候选配置中五槽均 `enabled=false`，`protocol_confirmed=false`，不会自动向探头发命令。
确认协议并显式启用后，同一总线每次只有一个请求事务。

## 分层和接口

| 文件（相对 f407_eide） | 职责 |
| --- | --- |
| `BSP/Inc/board_pins.h` | 映射 CubeMX 标签，集中管理 DE 电平 |
| `BSP/Inc/bsp_rs485.h`、`BSP/Src/bsp_rs485.c` | IT 收发、带时间戳的接收队列、方向切换、超时及恢复 |
| `BSP/Inc/bsp_rs485_irq.h` | USART3 HAL 回调的内部桥接接口 |
| `BSP/Inc/bsp_ultrasonic_protocol.h`、`BSP/Src/bsp_ultrasonic_protocol.c` | 无 HAL 依赖的 CRC、03/单寄存器编码、完整帧校验和流解析 |
| `BSP/Inc/bsp_ultrasonic.h`、`BSP/Src/bsp_ultrasonic.c` | 五槽地址配置、单事务轮询、逐路数据和统计 |
| `BSP/Inc/bsp_board.h`、`BSP/Src/bsp_board.c` | 初始化接入，提供 `g_rs485_init_status` 初始结果 |
| `App/Inc/app_bringup.h`、`App/Src/app_bringup.c` | CAN 处理之后推进超声波；保留现有 LED 和电池调度 |
| `Core/Inc/usart.h`、`Core/Src/usart.c` | CubeMX 初始化和 USER CODE 内的实例分发回调 |

新增生成配置还涉及 `.ioc`、`Core/Inc/main.h`、`stm32f4xx_hal_conf.h`、`stm32f4xx_it.h`，
以及 `Core/Src/main.c`、`gpio.c`、`stm32f4xx_it.c`。新增 HAL UART 头/源来自固定 v1.8.6，
没有修改供应商实现；哈希见 [依赖记录](dependencies.md)。本轮没有修改 CAN 业务协议。

RS485 使用单字节 IT 接收，127字节可用队列；接收中断保存到达 tick，解析在主循环完成。
发送复制最多16字节后返回，正常切向只在 HAL IT 的 TC 完成回调执行；TXE 装载完成不释放 DE。
发送超时100ms、UART 错误、队列溢出或 HAL 启动失败会中止本次事务，主循环恢复接收。
恢复失败每5ms再尝试；没有 UART DMA，Abort 不等待 DMA 或串口发送完成。
`bsp_rs485_get_stats` 提供当前状态、TC完成次数、UART错误、溢出、TX超时和恢复统计。
`g_rs485_init_status` 只保存初次初始化结果，不代表后续实时健康状态。

管理器状态顺序为等待总线空闲 → 等待请求 TC → 等待回复 → 下一启用槽。
响应超时从 TC 开始，按最后一个响应字节的 ISR 时间戳判断；主循环晚消费及时帧不会误计超时。
每次 process 最多处理128字节、最多启动一个请求，不等待某个探头，也不补发积压周期。
主循环仍需频繁运行；电池读取原有有限阻塞未改动，中断在此期间继续缓存。
满载时延、接收中断延迟和队列余量需上板测量，软件测试不证明这些实时指标。

## 候选协议与厂家待确认项

来源仅为厂家合集 `examples/modbus/modbus.ino`，核对记录见
[ultrasonic-reference-review.md](ultrasonic-reference-review.md)。没有据此认定实际水下模块支持该协议。

| 候选项 | 当前值/含义 | 启用前要求 |
| --- | --- | --- |
| 串口 | 9600、8数据位、无校验、1停止位 | 确认接口后缀及真实串口参数；变更时修改 .ioc 再生成 |
| 请求 | 功能03、可配置寄存器，固定读1个寄存器 | 核对实际型号的寄存器表 |
| 距离寄存器 | 默认 `0x0101` | 只是示例值；未套用 A05 的 `0x0106` |
| 数据 | 两字节高位在前；CRC16/Modbus低字节在前 | 确认单位、无回波/超量程/故障编码 |
| 地址 | 默认1～5，仅示例，全部禁用 | 核对是否支持寻址、如何改址及掉电保存 |
| 响应超时 | 150ms | 软件候选，需按厂家最长响应时间设置 |
| 请求起始间隔 | 全总线500ms | 示例周期，不能当作最小测量或发射周期 |
| 数据过期 | 5000ms | 应用策略值，需按所需更新速度设置 |

完整型号/后缀、协议版本、探头外部供电范围与线序仍待确认。
RS485 是电气层，Modbus 是候选协议层；参考包有例程不等于探头支持。
代码没有改址、模式切换、声学触发命令；没有引入 Arduino 依赖、Trig/Echo 或 A02 I²C 寄存器。
读取实时结果不证明触发新的声学测量，依次读取也不证明错峰发射或消除串扰。

完整帧解码先验证长度，再验证地址、功能、字节数和 CRC；正常固定7字节、83异常固定5字节。
失败不修改输出。流解析使用7字节窗口，支持分段、噪声、坏帧后的重新同步；
未知功能码不会生成有效读数，无法识别的流量最终由事务超时结束。
5ms静默/半帧断开阈值按候选9600/8N1选取，受1ms tick量化限制；这是候选软件边界，
并未完成严格 RTU 时序或协议认证。更换波特率/帧格式时同步重算静默阈值和TX超时。
Modbus 无事务号且读响应不回显寄存器，极迟到的同地址旧回复无法完全辨别，
须依据实际设备最长响应时间和工作模式设置超时/间隔。

## 数据语义与调用方法

所有管理器 API 仅由同一主循环调用，不可从 ISR/并发任务调用。
HAL tick 为1ms，process/get 应频繁执行，不能跨越半个 tick 周期才服务一次。
时间参数范围1～INT32_MAX；运行时间和tick回绕不要求重新初始化。

`bsp_ultrasonic_get(channel, now, &sample)` 的槽索引为0～4，与物理接口编号不绑定，设备由地址识别。

| 字段 | 解释 |
| --- | --- |
| `has_sample` | 至少成功接收过一帧 |
| `distance_raw` | 最后成功帧的16位原始字段；不能直接假定实际单位是mm |
| `valid` | 最近事务成功、未停止、未过期；新事务PENDING或失败会置false |
| `stale` | 最后成功数据已过期，锁存到下次成功；无样本时为false |
| `updated_ms` / `age_ms` | 最后成功帧末字节到达时间/年龄；极旧样本年龄不保证精确，始终用stale判断 |
| `last_result` | NONE、PENDING、成功、超时、通信错误、设备异常或停止 |
| `timeout_count` / `communication_errors` | 逐路响应超时/传输失败次数 |
| `protocol_errors` / `last_protocol_error` | 校验失败次数/最近校验错误；成功后累计值保留 |
| `exception_code` | 最近事务的设备异常码，新请求开始时清零 |

`valid` 表示通信读数可用，尚未判断未知型号的特殊距离编码；不是已确认“测到真实障碍物”。
失败保留距离与更新时间供诊断，调用方不得将旧值当作本次成功数据。
stop取消事务并令样本无效，保留历史；configure只允许停止时调用，成功后清样本与统计。
start要求协议已确认、至少一个启用地址；启用地址必须唯一且在1～247之间，不支持广播读。

以下函数展示**取得厂家依据后**单探头启用的接入方式，不在默认固件中调用。
地址、寄存器和所有时间参数由已经核实的配置传入；串口参数须先在 .ioc 配好。

```c
#include "bsp_ultrasonic.h"
#include "bsp_board.h"

/* 仅主循环调用，板级初始化已完成且管理器已停止；传入值必须先核实。 */
bsp_ultrasonic_status_t app_enable_verified_probe(uint8_t address, uint16_t reg,
    uint32_t reply_timeout_ms, uint32_t request_interval_ms, uint32_t stale_after_ms)
{
    bsp_ultrasonic_config_t config;
    bsp_ultrasonic_candidate_config(&config);
    config.devices[0].address = address;
    config.devices[0].enabled = true; /* 其余四槽仍禁用。 */
    config.distance_register = reg;
    config.response_timeout_ms = reply_timeout_ms;
    config.request_interval_ms = request_interval_ms;
    config.stale_after_ms = stale_after_ms;
    config.protocol_confirmed = true; /* 显式确认门控，不能在型号未知时设置。 */
    const uint32_t now = bsp_board_millis();
    bsp_ultrasonic_status_t status = bsp_ultrasonic_configure(&config, now);
    return status == BSP_ULTRASONIC_OK ? bsp_ultrasonic_start(now) : status;
}

/* process 已由 app_bringup_process 调用；后续业务在主循环读取快照。 */
void app_read_probe(void)
{
    bsp_ultrasonic_sample_t value;
    if (bsp_ultrasonic_get(0U, bsp_board_millis(), &value) && value.valid) {
        /* 厂家单位/特殊编码确认后再换算与上报；本轮没有添加CAN业务消息。 */
    }
}
```

## 软件验证与文件清单

复用 `tests/run_host_tests.ps1`，新增 `test_ultrasonic_protocol.c` 和 `test_ultrasonic.c`，
扩展 `test_bringup.c` 检查板级初始化和每轮调度；更新HAL替身并增加 `tests/stubs/usart.h`。
bring-up测试不提供 start 替身，若App误加入自动启动会在链接时失败。

2026-12-08 执行结果：

- 原有bring-up、battery、CAN（含3种初始化失败路径）、App CAN、三节点协议测试全部通过。
- 新增协议测试通过：固定请求/响应/异常CRC、可配置地址/寄存器、短帧、错误地址/功能/字节数/CRC、
  失败输出保护、所有分段点、噪声与坏帧后重同步，以及1000轮确定性噪声压力。
- 新增集成测试通过：默认禁发、确认门控、重复地址拒绝、稀疏槽/非默认地址、五路轮询、
  单路断线和恢复、历史/过期、响应到达与消费时间差、帧间断开、停止/重启、tick回绕和长时间静默。
- 传输测试覆盖：发送区复制、TC前保持DE、RXNE与静默门控、其他串口过滤、队列回绕/溢出、
  TX超时、UART错误、HAL启动/Abort/接收重启失败与有限重试、PRIMASK恢复，以及TC/响应在状态快照后到达的中断交错。
- CubeMX现有脚本重新生成成功，非空USER CODE块保留检查通过；生成差异未改时钟/ADC/CAN配置。
- EIDE完整构建37个C文件、1个汇编文件成功，无编译错误/警告；ELF、HEX、BIN、MAP生成。

重现命令、固件大小和构建原始输出见 [验证记录](build-ultrasonic-2026-12-08.txt)。
本轮文档更新为本文件、README、依赖记录、CubeMX工作流及验证记录；其余已有修改保持。

## 首板：从单探头扩展到五探头

1. 先核对实板 MCU/收发器/网络和接口针序，确认供电、A/B极性、共地及终端/偏置装配；
   五接口没有探头供电输出，按厂家要求单独供电。默认固件下观测PD10保持接收且无请求。
2. 取得完整型号与协议后，只接一只探头，核对波特率、帧格式、出厂地址、寄存器和特殊编码。
   使用逻辑分析仪核对请求CRC、最后停止位与DE下降沿、响应时间；记录实际收发波形。
3. 显式开启一个槽；按厂家规定的介质、安装和已知距离测试，确认单位、盲区、无回波和超量程行为。
   拔掉探头验证timeout/valid/stale，重新接回验证恢复，并同时观察LED、电池和CAN。
4. 各探头单独连接，严格按厂家确认的方法设置不同地址；逐只断电重启确认保存。
   在不知道改址方法或尚有重复地址时，不将多只探头同时启用。
5. 从两只逐步增加到五只，配置已确认的唯一地址并逐槽启用；检查读数归属、轮询周期、
   单路离线对其他路的影响及总线错误计数。电脑不接入时也验证F407与ESP32的CAN通信。
6. 单独评估水下多探头声学串扰。若需要按地址触发或切换工作模式，取得协议后再开发并实测；
   本轮只实现读结果，不能据轮询顺序宣称已经避免串扰。
