/*********************************************************************************************************************
 * 文件名称：bsp_ultrasonic.h
 * 文件说明：共享 RS485 总线的五设备候选 Modbus 距离读取管理器。
 *
 * 主要功能：单事务非阻塞轮询、逐路结果/超时/通信错误统计、数据过期和时间回绕处理。
 * 硬件资源：USART3、PD8/TX、PD9/RX、PD10/方向；五接口共用总线，不是五个独立串口。
 * 依赖关系：bsp_rs485 和纯 C 的 bsp_ultrasonic_protocol；本层不直接调用 HAL，不操作 CAN。
 * 初始化顺序：CubeMX GPIO/USART3 -> bsp_rs485_init -> bsp_ultrasonic_init -> 主循环 process。
 * 使用方法：默认保持停止。确认实际型号/协议/地址后，取得 candidate_config，逐项修改并 configure，
 *           显式设置 protocol_confirmed=true、启用设备后才能 start；get 取得后续上报用的逐路快照。
 * 注意事项：所有接口仅供同一主循环调用，不可在 ISR 或并发任务中调用；process 有界且不等待串口。
 *           地址 1..5、9600/8N1、寄存器 0x0101 和毫米含义均为候选，默认五路禁用且禁止自动发命令。
 *           只读取结果，不发送改址/模式/触发命令，不代表错峰声学发射或消除串扰。无事务号的 Modbus
 *           无法完全辨别极迟到的同地址旧响应。每次调度/读取间隔应小于 2^31 ms，HAL tick 必须为 1ms。
 *           valid 仅表明本次通信成功且未过期；尚未按未知型号过滤无回波、越界等特殊距离编码。
 * 修改方式：串口配置在 .ioc 维护；厂家确认后再修改候选参数或另行扩展协议，勿将示例写成硬件规格。
 *********************************************************************************************************************/
#ifndef BSP_ULTRASONIC_H
#define BSP_ULTRASONIC_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "bsp_ultrasonic_protocol.h"
#ifdef __cplusplus
extern "C" {
#endif

#define BSP_ULTRASONIC_CHANNELS 5U /* 五个逻辑设备槽，启用地址必须唯一且已在探头端配置。 */

typedef struct {
    uint8_t address; /* Modbus 单播 1..247；本模块不负责改址。 */
    bool enabled; /* 未确认设备接入/地址时保持 false。 */
} bsp_ultrasonic_device_t;
typedef struct {
    bsp_ultrasonic_device_t devices[BSP_ULTRASONIC_CHANNELS];
    uint16_t distance_register; /* 候选 0x0101，功能 03、数量 1。 */
    uint32_t response_timeout_ms; /* 从请求 TC 到接收最后字节的上限，边界值视为超时。 */
    uint32_t request_interval_ms; /* 全总线两次请求开始的最小间隔，不是探头测量周期。 */
    uint32_t stale_after_ms; /* 成功样本的有效年龄上限，达到即过期。 */
    bool protocol_confirmed; /* 必须由应用在取得厂家/单探头验证依据后显式设置。 */
} bsp_ultrasonic_config_t;

/* API 返回值：门控与配置错误不发出任何请求。 */
typedef enum {
    BSP_ULTRASONIC_OK = 0, BSP_ULTRASONIC_ARGUMENT, BSP_ULTRASONIC_BUSY,
    BSP_ULTRASONIC_UNCONFIRMED, BSP_ULTRASONIC_NO_DEVICE
} bsp_ultrasonic_status_t;
/* 本次事务结果；失败/PENDING 时历史距离仍保留，但 valid=false。 */
typedef enum {
    BSP_ULTRASONIC_NONE = 0, BSP_ULTRASONIC_PENDING, BSP_ULTRASONIC_SAMPLE_OK,
    BSP_ULTRASONIC_TIMEOUT, BSP_ULTRASONIC_COMM_ERROR, BSP_ULTRASONIC_EXCEPTION,
    BSP_ULTRASONIC_STOPPED
} bsp_ultrasonic_result_t;
typedef struct {
    uint8_t address; /* 当前槽配置的总线地址；槽索引与地址不是同一概念。 */
    /* enabled 来自配置；has_sample 表示曾收到成功帧；valid 表示本次事务成功且未过期。
     * stale 在旧样本达到期限后锁存，直到新成功帧或重置；失败/PENDING 不清历史距离。
     * 无样本时 stale=false、valid=false，不能仅凭 stale=false 使用 distance_raw。 */
    bool enabled, has_sample, valid, stale;
    uint16_t distance_raw; /* 原始字段；厂家示例按 mm，实际单位待确认。 */
    uint32_t updated_ms, age_ms; /* 最后成功帧末字节的 tick 与年龄；无样本为0，极旧样本年龄不保证精确。 */
    bsp_ultrasonic_result_t last_result; /* 最近事务结果或 PENDING/STOPPED；过期另由 stale 表示。 */
    /* success_count / timeout_count 按事务累计；communication_errors 记录传输层失败。
     * protocol_errors 按坏候选帧累计，一笔事务可多次累加后仍收到成功帧；计数自然回绕。 */
    uint32_t success_count, timeout_count, communication_errors, protocol_errors;
    bsp_ultrasonic_protocol_status_t last_protocol_error; /* 最近一次解析错误；成功不会清除历史错误。 */
    uint8_t exception_code; /* 最近一次事务的设备异常码，开始新事务时清零。 */
} bsp_ultrasonic_sample_t;

/** 功能：填充候选配置；参数：非空输出；返回：无；前提：主循环。
 * 不改变运行状态、不发送数据；五地址示例全部禁用，protocol_confirmed=false。 */
void bsp_ultrasonic_candidate_config(bsp_ultrasonic_config_t *config);
/** 功能：初始化为停止状态；参数：当前 tick；返回：无；前提：RS485 已初始化、主循环。
 * 重复调用会先停止已有事务；无串口等待，不发送命令。 */
void bsp_ultrasonic_init(uint32_t now);
/** 功能：应用配置并清样本/统计；参数：非空配置和当前 tick；返回：状态。
 * 前提：已 init 且停止、主循环；时间参数为 1..INT32_MAX。失败保留原配置，不发送数据。 */
bsp_ultrasonic_status_t bsp_ultrasonic_configure(const bsp_ultrasonic_config_t *config, uint32_t now);
/** 功能：允许轮询；参数：当前 tick；返回：状态；前提：已 init、协议确认且至少一槽启用。
 * 仅主循环，无等待；实际请求由后续 process 在静默间隔满足后发起。 */
bsp_ultrasonic_status_t bsp_ultrasonic_start(uint32_t now);
/** 功能：停止并取消事务，保留历史读数但全部无效；参数/返回：无。
 * 前提：主循环；中止 RS485 并恢复接收，无等待、不发送命令。 */
void bsp_ultrasonic_stop(void);
/** 功能：推进轮询和 RS485 恢复；参数：当前 tick；返回：无；前提：已 init、主循环频繁调用。
 * 每次最多消费 128 字节、最多启动一个请求；不补发积压周期，停止时也清理接收噪声。 */
void bsp_ultrasonic_process(uint32_t now);
/** 功能：取得逐路一致快照；参数：槽索引 0..4、当前 tick、非空输出；返回：参数是否合法。
 * 前提：已 init、同一主循环；无等待。仅 valid=true 表示当前通信读数；实际物理有效性需按厂家特殊编码判断。
 * age_ms 对半周期以内的正常样本给出真实差值；极旧样本以 stale 判定，不能用年龄替代该标志。 */
bool bsp_ultrasonic_get(size_t channel, uint32_t now, bsp_ultrasonic_sample_t *sample);
#ifdef __cplusplus
}
#endif
#endif /* BSP_ULTRASONIC_H */
