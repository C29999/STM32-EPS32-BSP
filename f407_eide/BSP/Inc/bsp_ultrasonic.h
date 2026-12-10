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

/**
 * @brief 填写供核对的候选参数，不改变管理器内部配置或运行状态。
 * @param config 输出配置；空指针时无操作，非空时覆盖整个结构。
 * @pre 仅主循环调用；不要求先 init。
 * @return 无；生成地址 1..5、寄存器 0x0101、150ms 响应期限、500ms 请求间隔和 5000ms 过期时间。
 * @note 五槽均禁用，protocol_confirmed=false；这些是软件候选值，不是已确认探头规格。
 */
void bsp_ultrasonic_candidate_config(bsp_ultrasonic_config_t *config);
/**
 * @brief 用默认候选参数建立停止状态，并清空所有样本和统计。
 * @param now 与 HAL_GetTick 同源的当前毫秒计数。
 * @pre RS485 已初始化；仅主循环调用。
 * @return 无；不发送协议命令、不等待串口。
 * @note 重复调用会先 stop 取消旧事务，再恢复候选配置；原有启用槽和协议确认标记被清除。
 */
void bsp_ultrasonic_init(uint32_t now);
/**
 * @brief 校验并复制完整配置，同时清空样本、统计和事务解析状态。
 * @param config 非空配置；三个时间参数均为 1..INT32_MAX ms；所有槽地址均须在 1..247。
 * @param now 与 HAL_GetTick 同源的当前毫秒计数。
 * @pre 已 init 且处于停止状态；仅主循环调用，启用槽之间的地址不能重复。
 * @return OK、ARGUMENT 或 BUSY；失败保留原配置和样本，成功后调用方可复用 config。
 * @note 允许保存未确认或全禁用的配置，但 start 会拒绝这些配置；configure 本身不发送请求。
 */
bsp_ultrasonic_status_t bsp_ultrasonic_configure(const bsp_ultrasonic_config_t *config, uint32_t now);
/**
 * @brief 开启轮询许可，从第一个启用槽开始安排请求。
 * @param now 与 HAL_GetTick 同源的当前毫秒计数。
 * @pre 已 init，protocol_confirmed=true 且至少一槽启用；仅主循环调用。
 * @return OK、ARGUMENT、BUSY、UNCONFIRMED 或 NO_DEVICE；已运行时返回 BUSY。
 * @note 不在本函数发送；后续 process 等待传输层就绪和总线静默后发起请求。
 *       OK 不代表底层已恢复或探头在线；start 不清历史样本和统计。
 */
bsp_ultrasonic_status_t bsp_ultrasonic_start(uint32_t now);
/**
 * @brief 停止轮询、取消底层事务，并将全部样本标为无效。
 * @pre 仅主循环调用；初始化前无操作。
 * @return 无；清解析窗口，保留历史距离、成功时间戳和累计统计。
 * @note 启用槽的 last_result 改为 STOPPED；不关闭探头电源，底层继续尝试恢复接收。
 */
void bsp_ultrasonic_stop(void);
/**
 * @brief 单步推进 RS485 恢复、请求完成判断、响应解析、超时及样本过期。
 * @param now 与 HAL_GetTick 同源的本轮毫秒计数，不能使用另一个起点的时钟。
 * @pre 已 init；仅主循环频繁调用，两次服务间隔小于 2^31 ms。
 * @return 无；每次最多消费 128 字节、最多启动一个请求，不等待响应或补发积压周期。
 * @note 停止状态仍服务底层恢复并消费无关字节；不能让其他模块同时读取 RS485 队列。
 *       本轮先处理已按时到达的字节，再判断响应超时，避免消费延迟误判。
 */
void bsp_ultrasonic_process(uint32_t now);
/**
 * @brief 更新过期标记并复制指定槽的样本快照。
 * @param channel 逻辑槽索引 0..4；不是 Modbus 地址。
 * @param now 与 HAL_GetTick 同源的当前毫秒计数，用于过期判断及 age_ms。
 * @param sample 非空输出；仅返回 true 时覆盖，失败保持原值。
 * @pre 已 init；与 process 在同一主循环调用，无等待。
 * @return true 表示取得快照，false 表示未初始化或参数非法；true 不等于测距有效。
 * @note 使用距离还须检查 valid，并按厂家说明处理无回波等特殊编码。
 *       本函数会更新各槽过期标记，但不发送请求；极旧样本以 stale 判断，不单独依赖 age_ms。
 */
bool bsp_ultrasonic_get(size_t channel, uint32_t now, bsp_ultrasonic_sample_t *sample);
#ifdef __cplusplus
}
#endif
#endif /* BSP_ULTRASONIC_H */
