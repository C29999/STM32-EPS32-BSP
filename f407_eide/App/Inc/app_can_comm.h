/*********************************************************************************************************************
 * 文件名称：app_can_comm.h
 * 文件说明：F407侧CAN通信适配，将BSP收发连接到common中的三节点协议和链路层。
 * 功能说明：独立心跳、主动探测ESP32、响应ESP32/电脑的PING、缓存定向或广播业务消息。
 * 依赖关系：bsp_can、bsp_board、can_link/can_protocol；从app_bringup初始化和主循环调用。
 * 使用方法：板级CAN初始化完成后init；频繁process；业务通过send_data/receive传送最多6字节载荷。
 *           ESP32复用common并提供TWAI适配；主机为可选节点，不是主从调度器，不转发双MCU数据。
 * 注意事项：本模块是BSP接收队列的唯一消费者；业务不得再直接调用bsp_can_receive抢走协议帧。
 *           每轮最多消费16帧，业务队列8条，满时丢新消息并计数；没有RTOS并发或动态分配。
 *           DATA是尽力交付，不自动重试；正式命令的应答、幂等、分片和安全策略后续按业务定义。
 *           所有接口仅主循环调用，禁止ISR调用；链路、节点和 BSP 调试快照每 100ms 刷新一次。
 *********************************************************************************************************************/
#ifndef APP_CAN_COMM_H
#define APP_CAN_COMM_H
#include "bsp_can.h"
#include "can_link.h"
#ifdef __cplusplus
extern "C" {
#endif
#define APP_CAN_OBSERVER_INTERVAL_MS 100U
#define APP_CAN_RX_BUDGET 16U
#define APP_CAN_DATA_CAPACITY 8U
#define APP_CAN_ESP32_PROBE_MS 2000U /* 不以电脑在线为条件；无副作用PING。 */
typedef struct {
    uint32_t rx_processed, rx_unsupported;
    uint32_t data_received, data_dropped;
    bsp_can_status_t last_tx_status;
} app_can_comm_stats_t;
extern volatile app_can_comm_stats_t g_app_can_comm;
extern volatile bsp_can_stats_t g_can_stats;
extern volatile can_link_stats_t g_can_link_stats;
extern volatile can_link_peer_t g_can_peers[CAN_NODE_COUNT]; /* 下标1=F407(本机不用)、2=ESP32、3=电脑。 */

/** @brief 初始化F407链路和业务队列，不等待电脑/ESP32，不重置BSP；无参数/返回值。 */
void app_can_comm_init(void);
/** @brief 主循环接收分发、刷新独立心跳、离线状态与ESP32探测；无参数/返回值。 */
void app_can_comm_process(void);
/** @brief 向目标或广播发送0..6字节业务数据。@return common提交结果；OK不代表应用送达。 */
can_link_result_t app_can_comm_send_data(uint8_t destination, const uint8_t *payload, uint8_t length);
/** @brief 向指定单播节点发起诊断探测。@return OK=事务建立，BUSY=该目标已有事务，INVALID=参数错误。 */
can_link_result_t app_can_comm_ping(uint8_t destination);
/** @brief 取最早业务消息，含源/目标/序号。@return false表示空队列或NULL参数，输出保持不变。 */
bool app_can_comm_receive(can_message_t *message);
#ifdef __cplusplus
}
#endif
#endif /* APP_CAN_COMM_H */
