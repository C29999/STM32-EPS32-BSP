#include "can_protocol.h"
#include <stddef.h>
#include <string.h>

bool can_protocol_node_valid(uint8_t node)
{
    return node > CAN_NODE_BROADCAST && node < CAN_NODE_COUNT;
}

/* 验证消息语义；保留类型、源广播和未知节点不进入上层状态机。 */
static bool message_valid(const can_message_t *message)
{
    if (message == NULL || !can_protocol_node_valid(message->source) ||
        message->destination >= CAN_NODE_COUNT || message->length > CAN_PROTOCOL_PAYLOAD_MAX) {
        return false;
    }
    switch (message->type) {
    case CAN_MSG_HEARTBEAT:
        return message->destination == CAN_NODE_BROADCAST && message->length == 6U && message->payload[1] == 0U;
    case CAN_MSG_PING:
    case CAN_MSG_PONG:
        return can_protocol_node_valid(message->destination) && message->destination != message->source &&
               message->length == 4U;
    case CAN_MSG_DATA:
        return message->destination != message->source;
    default:
        return false;
    }
}

bool can_protocol_encode(const can_message_t *message, can_protocol_frame_t *frame)
{
    if (frame == NULL || !message_valid(message)) return false;
    can_protocol_frame_t encoded = {0};
    encoded.id = (uint16_t)(((uint16_t)message->type << 8U) |
                           ((uint16_t)message->source << 4U) | message->destination);
    encoded.dlc = (uint8_t)(2U + message->length);
    encoded.data[0] = CAN_PROTOCOL_VERSION;
    encoded.data[1] = message->sequence;
    memcpy(&encoded.data[2], message->payload, message->length);
    *frame = encoded;
    return true;
}

bool can_protocol_decode(const can_protocol_frame_t *frame, can_message_t *message)
{
    if (frame == NULL || message == NULL || frame->id > 0x7FFU || frame->dlc < 2U || frame->dlc > 8U ||
        frame->data[0] != CAN_PROTOCOL_VERSION) return false;
    can_message_t decoded = {0};
    decoded.type = (uint8_t)((frame->id >> 8U) & 7U);
    decoded.source = (uint8_t)((frame->id >> 4U) & 15U);
    decoded.destination = (uint8_t)(frame->id & 15U);
    decoded.sequence = frame->data[1];
    decoded.length = (uint8_t)(frame->dlc - 2U);
    memcpy(decoded.payload, &frame->data[2], decoded.length);
    if (!message_valid(&decoded)) return false;
    *message = decoded;
    return true;
}

void can_protocol_write_u32(uint8_t *data, uint32_t value)
{
    for (uint32_t i = 0U; i < 4U; ++i) data[i] = (uint8_t)(value >> (8U * i));
}

uint32_t can_protocol_read_u32(const uint8_t *data)
{
    return (uint32_t)data[0] | ((uint32_t)data[1] << 8U) |
           ((uint32_t)data[2] << 16U) | ((uint32_t)data[3] << 24U);
}
