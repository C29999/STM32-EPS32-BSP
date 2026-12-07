/*********************************************************************************************************************
 * 文件名称：can_link.h
 * 文件说明：三节点CAN基础链路，提供独立心跳、对端在线状态、定向探测以及业务消息分发。
 * 依赖关系：can_protocol，端口提供非阻塞send函数和本地uint32毫秒时钟；不依赖任何MCU库或主机。
 * 初始化：can_link_init指定本机地址和端口回调；之后顺序调用on_frame和poll，禁止并发或ISR调用。
 * 使用方法：每节点每1000ms独立发心跳；3000ms没有收到该节点的有效可接收消息则置离线。
 *           can_link_ping建立面向一个节点的探测，匹配源/目标/序号/32位令牌的PONG才算探测成功。
 *           每目标独立待答槽，250ms重试，最多3次尝试（包括本地提交失败），不会阻塞其他节点。
 *           can_link_send_data发送最多6字节业务数据，接收经data回调转发，具体命令留给应用定义。
 * 注意事项：硬件ACK不代表目标节点存在；online仅表示最近接收到有效消息，PING成功也仅证明基础链路。
 *           自动重试只适用于无副作用PING。DATA不重试、不承诺去重/应答/可靠送达，不可直接当可靠控制RPC。
 *           重启后序号/令牌重置；未提供跨重启会话、防重放或身份认证。未来非幂等命令需单独设计。
 *           port必须同步复制发送帧且立即返回，true仅表示提交；回调不可重入本模块。无动态分配。
 *           poll使用本地时间差，可跨tick回绕；两个poll间隔须小于2^32ms，离线状态不会因回绕自动复活。
 *********************************************************************************************************************/
#ifndef CAN_LINK_H
#define CAN_LINK_H
#include "can_protocol.h"
#ifdef __cplusplus
extern "C" {
#endif
#define CAN_LINK_HEARTBEAT_MS 1000U
#define CAN_LINK_OFFLINE_MS 3000U
#define CAN_LINK_RETRY_MS 250U
#define CAN_LINK_MAX_ATTEMPTS 3U
#define CAN_LINK_PING_TIMEOUT_MS (CAN_LINK_RETRY_MS * CAN_LINK_MAX_ATTEMPTS) /* 事务总时限750ms。 */
typedef bool (*can_link_send_fn)(void *context, const can_protocol_frame_t *frame);
typedef void (*can_link_data_fn)(void *context, const can_message_t *message);
typedef enum { CAN_LINK_OK=0, CAN_LINK_INVALID, CAN_LINK_BUSY, CAN_LINK_TX_REJECTED } can_link_result_t;
typedef enum { CAN_PING_IDLE=0, CAN_PING_WAITING, CAN_PING_REPLIED, CAN_PING_TIMEOUT } can_ping_state_t;
typedef struct {
    bool seen, online;              /* online在poll/on_frame中更新；seen记录是否曾收到有效消息。 */
    uint32_t last_rx_ms;            /* 本地接收时间。 */
    bool heartbeat_seen;
    uint8_t flags;                  /* 最近心跳状态字节，语义由节点应用约定。 */
    uint32_t remote_uptime_ms;      /* 对端心跳中的时间，不参与本机超时判定。 */
    can_ping_state_t ping_state;
    uint8_t attempts;
    uint32_t started_ms;
    uint32_t last_attempt_ms;
    can_message_t pending_ping;    /* 重试保持相同序号和令牌。 */
} can_link_peer_t;
typedef struct {
    uint32_t tx_submitted, tx_rejected, rx_accepted, rx_invalid, rx_ignored;
    uint32_t ping_retries, ping_replied, ping_timeouts, pong_unmatched;
} can_link_stats_t;
typedef struct {
    bool initialized;
    uint8_t node, sequence;
    uint32_t token, last_heartbeat_ms;
    can_link_send_fn send;
    can_link_data_fn data;
    void *context;
    can_link_peer_t peers[CAN_NODE_COUNT];
    can_link_stats_t stats;
} can_link_t; /* 存储由调用方持有；字段供调试观察，不允许外部直接修改。 */

/** @brief 初始化或复位本地链路。@param link 实例。@param node 1..3唯一地址。@param now 本地ms。
 * @param send 非空非阻塞提交回调。@param data 可空业务消息回调。@param context 传给回调的上下文。
 * @return OK或INVALID；非法参数时不改写实例。不会启动硬件或等待其他节点。 */
can_link_result_t can_link_init(can_link_t *link, uint8_t node, uint32_t now,
                                can_link_send_fn send, can_link_data_fn data, void *context);
/** @brief 分发一个收到的标准数据帧；now为本地接收ms，非法帧只计数；无返回值。 */
void can_link_on_frame(can_link_t *link, const can_protocol_frame_t *frame, uint32_t now);
/** @brief 推进独立心跳、离线和PING重试；flags为本机心跳标志，now为本地ms；无返回值。 */
void can_link_poll(can_link_t *link, uint32_t now, uint8_t flags);
/** @brief 向destination发起无副作用探测。@return OK=已建立事务（非已送达），BUSY=该目标正等待，INVALID=参数错误。 */
can_link_result_t can_link_ping(can_link_t *link, uint8_t destination, uint32_t now);
/** @brief 尽力发送业务数据，length为0..6，非零时payload不可空。@return OK仅表示提交，或INVALID/TX_REJECTED。 */
can_link_result_t can_link_send_data(can_link_t *link, uint8_t destination, const uint8_t *payload, uint8_t length);
#ifdef __cplusplus
}
#endif
#endif /* CAN_LINK_H */
