#include "can_link.h"
#include <stddef.h>
#include <string.h>

/* 将协议消息交给端口；不等待邮箱完成或远端应答。 */
static bool submit(can_link_t *link, const can_message_t *message)
{
    can_protocol_frame_t frame;
    if (!can_protocol_encode(message, &frame) || !link->send(link->context, &frame)) {
        ++link->stats.tx_rejected;
        return false;
    }
    ++link->stats.tx_submitted;
    return true;
}

/* 一次PING尝试包含本地拒绝，确保bus-off/邮箱满时事务也有有限结束路径。 */
static void ping_attempt(can_link_t *link, can_link_peer_t *peer, uint32_t now)
{
    ++peer->attempts;
    peer->last_attempt_ms = now;
    (void)submit(link, &peer->pending_ping);
}

can_link_result_t can_link_init(can_link_t *link, uint8_t node, uint32_t now,
                                can_link_send_fn send, can_link_data_fn data, void *context)
{
    if (link == NULL || !can_protocol_node_valid(node) || send == NULL) return CAN_LINK_INVALID;
    *link = (can_link_t){0};
    link->node = node;
    link->last_heartbeat_ms = now;
    link->send = send;
    link->data = data;
    link->context = context;
    link->initialized = true;
    return CAN_LINK_OK;
}

can_link_result_t can_link_ping(can_link_t *link, uint8_t destination, uint32_t now)
{
    if (link == NULL || !link->initialized || !can_protocol_node_valid(destination) ||
        destination == link->node) return CAN_LINK_INVALID;
    can_link_peer_t *peer = &link->peers[destination];
    if (peer->ping_state == CAN_PING_WAITING) return CAN_LINK_BUSY;
    peer->pending_ping = (can_message_t){.type=CAN_MSG_PING, .source=link->node,
        .destination=destination, .sequence=link->sequence++, .length=4U};
    can_protocol_write_u32(peer->pending_ping.payload, ++link->token);
    peer->attempts = 0U;
    peer->started_ms = now;
    peer->ping_state = CAN_PING_WAITING;
    ping_attempt(link, peer, now);
    return CAN_LINK_OK;
}

can_link_result_t can_link_send_data(can_link_t *link, uint8_t destination, const uint8_t *payload, uint8_t length)
{
    if (link == NULL || !link->initialized || destination >= CAN_NODE_COUNT || destination == link->node ||
        length > CAN_PROTOCOL_PAYLOAD_MAX || (length != 0U && payload == NULL)) return CAN_LINK_INVALID;
    can_message_t message = {.type=CAN_MSG_DATA, .source=link->node, .destination=destination,
                             .sequence=link->sequence++, .length=length};
    if (length != 0U) memcpy(message.payload, payload, length);
    return submit(link, &message) ? CAN_LINK_OK : CAN_LINK_TX_REJECTED;
}

void can_link_on_frame(can_link_t *link, const can_protocol_frame_t *frame, uint32_t now)
{
    if (link == NULL || !link->initialized) return;
    can_message_t message;
    if (!can_protocol_decode(frame, &message)) {
        ++link->stats.rx_invalid;
        return;
    }
    if (message.source == link->node || (message.destination != CAN_NODE_BROADCAST &&
                                        message.destination != link->node)) {
        ++link->stats.rx_ignored;
        return;
    }
    ++link->stats.rx_accepted;
    can_link_peer_t *peer = &link->peers[message.source];
    peer->seen = true;
    peer->online = true;
    peer->last_rx_ms = now;
    switch (message.type) {
    case CAN_MSG_HEARTBEAT:
        peer->heartbeat_seen = true;
        peer->flags = message.payload[0];
        peer->remote_uptime_ms = can_protocol_read_u32(&message.payload[2]);
        break;
    case CAN_MSG_PING:
        /* 无副作用PING可重复回复；绝不将PONG再次当请求，避免应答回环。 */
        message.type = CAN_MSG_PONG;
        message.destination = message.source;
        message.source = link->node;
        (void)submit(link, &message);
        break;
    case CAN_MSG_PONG:
        /* 主循环可能先处理RX再poll；迟到的PONG也必须遵守事务总时限。 */
        if (peer->ping_state == CAN_PING_WAITING && (uint32_t)(now - peer->started_ms) >= CAN_LINK_PING_TIMEOUT_MS) {
            peer->ping_state = CAN_PING_TIMEOUT;
            ++link->stats.ping_timeouts;
        }
        if (peer->ping_state == CAN_PING_WAITING && message.sequence == peer->pending_ping.sequence &&
            memcmp(message.payload, peer->pending_ping.payload, 4U) == 0) {
            peer->ping_state = CAN_PING_REPLIED;
            ++link->stats.ping_replied;
        } else {
            ++link->stats.pong_unmatched;
        }
        break;
    case CAN_MSG_DATA:
        if (link->data != NULL) link->data(link->context, &message);
        break;
    default:
        break; /* decoder已拒绝保留类型。 */
    }
}

void can_link_poll(can_link_t *link, uint32_t now, uint8_t flags)
{
    if (link == NULL || !link->initialized) return;
    for (uint8_t node = 1U; node < CAN_NODE_COUNT; ++node) {
        if (node == link->node) continue;
        can_link_peer_t *peer = &link->peers[node];
        if (peer->online && (uint32_t)(now - peer->last_rx_ms) >= CAN_LINK_OFFLINE_MS) peer->online = false;
        if (peer->ping_state == CAN_PING_WAITING) {
            if ((uint32_t)(now - peer->started_ms) >= CAN_LINK_PING_TIMEOUT_MS) {
                peer->ping_state = CAN_PING_TIMEOUT;
                ++link->stats.ping_timeouts;
            } else if (peer->attempts < CAN_LINK_MAX_ATTEMPTS &&
                       (uint32_t)(now - peer->last_attempt_ms) >= CAN_LINK_RETRY_MS) {
                ++link->stats.ping_retries;
                ping_attempt(link, peer, now);
            }
        }
    }
    if ((uint32_t)(now - link->last_heartbeat_ms) >= CAN_LINK_HEARTBEAT_MS) {
        link->last_heartbeat_ms = now;
        can_message_t heartbeat = {.type=CAN_MSG_HEARTBEAT, .source=link->node,
            .destination=CAN_NODE_BROADCAST, .sequence=link->sequence++, .length=6U};
        heartbeat.payload[0] = flags;
        can_protocol_write_u32(&heartbeat.payload[2], now);
        (void)submit(link, &heartbeat);
    }
}
