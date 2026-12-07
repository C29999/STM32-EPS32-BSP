/*********************************************************************************************************************
 * 文件名称：can_protocol.h
 * 文件说明：F407、ESP32-P4和可选电脑共用的经典CAN协议V1，仅包含与平台无关的编码定义。
 * 功能说明：11位ID同时包含消息类型、源节点和目标节点；所有节点直接通信，不依赖主机转发或授时。
 * 帧格式：ID[10:8]=类型，[7:4]=源地址，[3:0]=目标地址；data[0]=版本，data[1]=序号，其余0..6字节载荷。
 * 节点分配：0=广播目标、1=F407、2=ESP32-P4、3=电脑；4..15保留，禁止作为源或单播目标。
 * 依赖关系：仅依赖C标准类型，无HAL、ESP-IDF或操作系统；物理总线统一经典CAN 500kbit/s。
 * 使用方法：端口层先拒绝扩展帧/远程帧/CAN FD，再调用decode；发送用encode，显式逐字节编码。
 * 注意事项：没有结构体直接上总线；不增加额外CRC。数据帧为尽力交付，不定义控制命令或大包分片。
 *           类型0/1/5/7保留；心跳只能广播，PING/PONG只能单播；业务DATA可单播或广播。
 * 修改说明：改变线上格式须升级版本并同步三端；旧0x700/701/702单板测试已停用，不兼容V1。
 *********************************************************************************************************************/
#ifndef CAN_PROTOCOL_H
#define CAN_PROTOCOL_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define CAN_PROTOCOL_VERSION 1U
#define CAN_PROTOCOL_BITRATE 500000U
#define CAN_PROTOCOL_PAYLOAD_MAX 6U
#define CAN_NODE_COUNT 4U /* 包含广播槽；仅1..3为有效发送节点。 */
typedef enum { CAN_NODE_BROADCAST=0, CAN_NODE_F407=1, CAN_NODE_ESP32=2, CAN_NODE_HOST=3 } can_node_t;
typedef enum { CAN_MSG_PING=2, CAN_MSG_PONG=3, CAN_MSG_DATA=4, CAN_MSG_HEARTBEAT=6 } can_message_type_t;

typedef struct {
    uint16_t id;                    /* 标准11位ID，不含IDE/RTR标志；大于0x7FF拒绝。 */
    uint8_t dlc;                    /* 线上长度2..8。 */
    uint8_t data[8];                /* 编码器将DLC以外的字节清零。 */
} can_protocol_frame_t;
typedef struct {
    uint8_t type, source, destination, sequence;
    uint8_t length;                 /* payload有效长度0..6。 */
    uint8_t payload[CAN_PROTOCOL_PAYLOAD_MAX];
} can_message_t;

/** @brief 检查是否为已分配单播节点地址。@param node 节点数值。@return 1..3为true。 */
bool can_protocol_node_valid(uint8_t node);
/** @brief 校验并编码消息。@param message 输入消息。@param frame 输出帧。@return false时输出不变，指针不可为NULL。 */
bool can_protocol_encode(const can_message_t *message, can_protocol_frame_t *frame);
/** @brief 校验ID、版本、长度和消息用途。@param frame 标准数据帧。@param message 输出。@return false时输出不变。 */
bool can_protocol_decode(const can_protocol_frame_t *frame, can_message_t *message);
/** @brief 写入4字节小端整数；data须指向至少4字节可写缓冲区。无返回值。 */
void can_protocol_write_u32(uint8_t *data, uint32_t value);
/** @brief 读取4字节小端整数；data须指向至少4字节可读缓冲区。@return 解码值。 */
uint32_t can_protocol_read_u32(const uint8_t *data);
#ifdef __cplusplus
}
#endif
#endif /* CAN_PROTOCOL_H */
