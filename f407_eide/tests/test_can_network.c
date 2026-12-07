/* 三个真实common链路实例共享模拟广播总线；验证无主机运行、独立寻址和应用层应答。 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "can_link.h"

typedef struct {
    can_link_t link;
    bool connected, reject;
    uint32_t data_count, send_count;
    can_message_t last_data;
    can_protocol_frame_t last_frame;
} node_t;
static node_t nodes[CAN_NODE_COUNT];
static can_protocol_frame_t queue[512];
static unsigned head, tail, drop_pongs;

/* 只排队，不同步回调其他链路，符合端口不得重入的约定。 */
static bool send_port(void *context, const can_protocol_frame_t *frame)
{
    node_t *node = context;
    ++node->send_count; node->last_frame = *frame;
    if (node->reject) return false;
    assert(head < 512U); queue[head++] = *frame;
    return true; /* 即使目标离线，另一节点仍可能提供硬件ACK；这里仅模拟提交。 */
}

static void receive_data(void *context, const can_message_t *message)
{
    node_t *node = context; ++node->data_count; node->last_data = *message;
}

static void begin_bus(unsigned connected_mask, uint32_t now)
{
    memset(nodes, 0, sizeof(nodes)); head = 0U; tail = 0U; drop_pongs = 0U;
    for (uint8_t i = 1U; i < CAN_NODE_COUNT; ++i) {
        nodes[i].connected = (connected_mask & (1U << i)) != 0U;
        assert(can_link_init(&nodes[i].link, i, now, send_port, receive_data, &nodes[i]) == CAN_LINK_OK);
    }
}

/* 所有连接节点都能看到线上帧，common自行过滤目标，不由总线模拟器代替过滤。 */
static void drain(uint32_t now)
{
    unsigned budget = 128U;
    while (tail != head) {
        assert(budget-- != 0U); /* PONG回复环会在此失败。 */
        can_protocol_frame_t frame = queue[tail++];
        uint8_t source = (uint8_t)((frame.id >> 4U) & 15U);
        if ((frame.id >> 8U) == CAN_MSG_PONG && drop_pongs != 0U) { --drop_pongs; continue; }
        for (uint8_t i = 1U; i < CAN_NODE_COUNT; ++i) {
            if (nodes[i].connected && i != source) can_link_on_frame(&nodes[i].link, &frame, now);
        }
    }
    head = 0U; tail = 0U;
}

static void poll_all(uint32_t now)
{
    for (uint8_t i = 1U; i < CAN_NODE_COUNT; ++i) if (nodes[i].connected) can_link_poll(&nodes[i].link, now, i);
    drain(now);
}

/* 采用固定线上向量校验字节序、ID和版本，而非只验证编码器与解码器互相一致。 */
static void test_codec(void)
{
    can_message_t ping = {.type=CAN_MSG_PING,.source=CAN_NODE_HOST,.destination=CAN_NODE_ESP32,
                          .sequence=0x5AU,.length=4U,.payload={0x78U,0x56U,0x34U,0x12U}};
    can_protocol_frame_t frame;
    assert(can_protocol_encode(&ping, &frame));
    const uint8_t bytes[] = {1U,0x5AU,0x78U,0x56U,0x34U,0x12U,0U,0U};
    assert(frame.id == 0x232U && frame.dlc == 6U && memcmp(frame.data, bytes, 8U) == 0);
    can_message_t decoded;
    assert(can_protocol_decode(&frame, &decoded) && decoded.source == CAN_NODE_HOST);
    assert(decoded.destination == CAN_NODE_ESP32 && decoded.sequence == 0x5AU);
    assert(can_protocol_read_u32(decoded.payload) == 0x12345678U);
    uint8_t packed[4]; can_protocol_write_u32(packed, 0x89ABCDEFU);
    const uint8_t expected[] = {0xEFU,0xCDU,0xABU,0x89U}; assert(memcmp(packed, expected, 4U) == 0);
    for (unsigned length = 0U; length <= 6U; ++length) {
        ping.type = CAN_MSG_DATA; ping.length = (uint8_t)length; ping.destination = CAN_NODE_BROADCAST;
        assert(can_protocol_encode(&ping, &frame) && can_protocol_decode(&frame, &decoded));
        assert(decoded.length == length && decoded.destination == CAN_NODE_BROADCAST);
    }
    can_protocol_frame_t saved = frame;
    ping.length = 7U; assert(!can_protocol_encode(&ping, &frame) && memcmp(&saved, &frame, sizeof(frame)) == 0);
    ping.length = 0U; ping.source = 0U; assert(!can_protocol_encode(&ping, &frame));
    ping.source = 4U; assert(!can_protocol_encode(&ping, &frame));
    ping.source = 1U; ping.destination = 4U; assert(!can_protocol_encode(&ping, &frame));
    ping.destination = 1U; assert(!can_protocol_encode(&ping, &frame));
    assert(!can_protocol_encode(NULL, &frame) && !can_protocol_encode(&ping, NULL));
    can_message_t sentinel; memset(&sentinel, 0xA5, sizeof(sentinel)); decoded = sentinel;
    const uint16_t invalid_ids[] = {0x800U,0x702U,0x001U,0x101U,0x201U,0x242U,0x214U,0x211U,0x210U,0x612U};
    for (unsigned i = 0U; i < sizeof(invalid_ids)/sizeof(invalid_ids[0]); ++i) {
        frame = saved; frame.id = invalid_ids[i];
        assert(!can_protocol_decode(&frame, &decoded) && memcmp(&decoded, &sentinel, sizeof(decoded)) == 0);
    }
    frame = saved; frame.data[0] = 2U; assert(!can_protocol_decode(&frame, &decoded));
    frame = saved;
    for (unsigned len = 0U; len <= 255U; ++len) {
        frame.dlc = (uint8_t)len;
        assert(can_protocol_decode(&frame, &decoded) == (len >= 2U && len <= 8U));
    }
    assert(!can_protocol_decode(NULL, &decoded) && !can_protocol_decode(&frame, NULL));
}

/* 主机从启动起缺席：双MCU仍独立发送心跳、双向探测和数据。 */
static void test_without_host(void)
{
    begin_bus((1U << 1U) | (1U << 2U), 0U);
    assert(can_link_ping(&nodes[1].link, 2U, 0U) == CAN_LINK_OK);
    assert(can_link_ping(&nodes[2].link, 1U, 0U) == CAN_LINK_OK);
    drain(0U);
    assert(nodes[1].link.peers[2].ping_state == CAN_PING_REPLIED && nodes[2].link.peers[1].ping_state == CAN_PING_REPLIED);
    for (uint32_t now = 1000U; now <= 5000U; now += 1000U) poll_all(now);
    assert(nodes[1].link.peers[2].online && nodes[2].link.peers[1].online);
    assert(!nodes[1].link.peers[3].seen && !nodes[2].link.peers[3].online);
    const uint8_t payload[] = {0xA1U,0xB2U,0xC3U};
    assert(can_link_send_data(&nodes[1].link, 2U, payload, 3U) == CAN_LINK_OK); drain(5001U);
    assert(nodes[2].data_count == 1U && nodes[2].last_data.source == 1U && nodes[3].data_count == 0U);
    assert(can_link_send_data(&nodes[2].link, 1U, NULL, 0U) == CAN_LINK_OK); drain(5002U);
    assert(nodes[1].data_count == 1U && nodes[1].last_data.length == 0U);
}

/* 三节点同时运行，主机退出只改变其在线状态；随后可重新接入。 */
static void test_host_removal_and_routing(void)
{
    begin_bus(14U, 0U); poll_all(1000U);
    assert(nodes[1].link.peers[3].online && nodes[2].link.peers[3].online);
    assert(can_link_ping(&nodes[3].link, 1U, 1001U) == CAN_LINK_OK);
    assert(can_link_ping(&nodes[3].link, 2U, 1001U) == CAN_LINK_OK); drain(1001U);
    assert(nodes[3].link.peers[1].ping_state == CAN_PING_REPLIED && nodes[3].link.peers[2].ping_state == CAN_PING_REPLIED);
    uint8_t payload = 9U;
    assert(can_link_send_data(&nodes[3].link, 2U, &payload, 1U) == CAN_LINK_OK); drain(1002U);
    assert(nodes[2].data_count == 1U && nodes[1].data_count == 0U);
    nodes[3].connected = false;
    for (uint32_t now = 2000U; now <= 5000U; now += 1000U) {
        poll_all(now);
        assert(can_link_ping(&nodes[1].link, 2U, now) == CAN_LINK_OK); drain(now);
        assert(nodes[1].link.peers[2].ping_state == CAN_PING_REPLIED);
    }
    assert(!nodes[1].link.peers[3].online && !nodes[2].link.peers[3].online);
    assert(nodes[1].link.peers[2].online && nodes[2].link.peers[1].online);
    assert(can_link_send_data(&nodes[1].link, 2U, &payload, 1U) == CAN_LINK_OK); drain(5001U);
    assert(nodes[2].data_count == 2U);
    nodes[3].connected = true; poll_all(6000U);
    assert(nodes[1].link.peers[3].online && nodes[2].link.peers[3].online);
    assert(can_link_send_data(&nodes[1].link, CAN_NODE_BROADCAST, &payload, 1U) == CAN_LINK_OK); drain(6001U);
    assert(nodes[2].data_count == 3U && nodes[3].data_count == 1U && nodes[1].data_count == 0U);
}

/* 只有电脑能ACK时，ESP32探测仍必须超时；同时发给电脑的事务可独立成功。 */
static void test_missing_target(void)
{
    begin_bus((1U << 1U) | (1U << 3U), 0U);
    assert(can_link_ping(&nodes[1].link, 2U, 0U) == CAN_LINK_OK);
    assert(can_link_ping(&nodes[1].link, 3U, 0U) == CAN_LINK_OK); drain(0U);
    assert(nodes[1].link.peers[3].ping_state == CAN_PING_REPLIED);
    assert(can_link_ping(&nodes[1].link, 2U, 1U) == CAN_LINK_BUSY);
    poll_all(249U); assert(nodes[1].link.peers[2].attempts == 1U);
    poll_all(250U); poll_all(500U); poll_all(749U);
    assert(nodes[1].link.peers[2].attempts == 3U && nodes[1].link.peers[2].ping_state == CAN_PING_WAITING);
    poll_all(750U);
    assert(nodes[1].link.peers[2].ping_state == CAN_PING_TIMEOUT && nodes[1].link.stats.ping_timeouts == 1U);
    nodes[2].connected = true;
    assert(can_link_ping(&nodes[1].link, 2U, 751U) == CAN_LINK_OK); drain(751U);
    assert(nodes[1].link.peers[2].ping_state == CAN_PING_REPLIED);
}

/* 丢两次PONG后第三次成功；错误源、错误令牌和迟到应答不能误完成事务。 */
static void test_retry_and_reply_matching(void)
{
    begin_bus(14U, 0U); drop_pongs = 2U;
    assert(can_link_ping(&nodes[1].link, 2U, 0U) == CAN_LINK_OK); drain(0U);
    can_message_t reply = nodes[1].link.peers[2].pending_ping;
    reply.type = CAN_MSG_PONG; reply.source = 3U; reply.destination = 1U;
    can_protocol_frame_t frame; assert(can_protocol_encode(&reply, &frame));
    can_link_on_frame(&nodes[1].link, &frame, 1U);
    assert(nodes[1].link.peers[2].ping_state == CAN_PING_WAITING && nodes[1].link.stats.pong_unmatched == 1U);
    reply.source = 2U; reply.payload[0] ^= 1U; assert(can_protocol_encode(&reply, &frame));
    can_link_on_frame(&nodes[1].link, &frame, 2U);
    assert(nodes[1].link.peers[2].ping_state == CAN_PING_WAITING);
    poll_all(250U); poll_all(500U);
    assert(nodes[1].link.peers[2].ping_state == CAN_PING_REPLIED && nodes[1].link.stats.ping_retries == 2U);
    assert(nodes[2].send_count == 3U); /* 对重复PING只重发无副作用应答，不建立新的PING。 */
    assert(can_link_ping(&nodes[1].link, 2U, 501U) == CAN_LINK_OK);
    reply = nodes[1].link.peers[2].pending_ping; reply.type = CAN_MSG_PONG; reply.source = 2U; reply.destination = 1U;
    assert(can_protocol_encode(&reply, &frame));
    can_link_on_frame(&nodes[1].link, &frame, 1251U); /* RX先于poll也不得接受750ms后的旧应答。 */
    assert(nodes[1].link.peers[2].ping_state == CAN_PING_TIMEOUT);
    head = tail = 0U;
}

static void test_local_errors_wrap_and_delayed_poll(void)
{
    uint32_t start = UINT32_MAX - 100U;
    begin_bus(6U, start); nodes[1].reject = true;
    assert(can_link_ping(&nodes[1].link, 2U, start) == CAN_LINK_OK);
    can_link_poll(&nodes[1].link, start + 250U, 0U);
    can_link_poll(&nodes[1].link, start + 500U, 0U);
    can_link_poll(&nodes[1].link, start + 750U, 0U);
    assert(nodes[1].link.peers[2].ping_state == CAN_PING_TIMEOUT && nodes[1].link.stats.tx_rejected == 3U);
    assert(can_link_send_data(&nodes[1].link, 2U, NULL, 0U) == CAN_LINK_TX_REJECTED);
    nodes[1].reject = false;
    assert(can_link_ping(&nodes[1].link, 2U, start + 751U) == CAN_LINK_OK); drain(start + 751U);
    assert(nodes[1].link.peers[2].ping_state == CAN_PING_REPLIED);
    can_link_poll(&nodes[1].link, start + 3750U, 0U); assert(nodes[1].link.peers[2].online);
    can_link_poll(&nodes[1].link, start + 3751U, 0U); assert(!nodes[1].link.peers[2].online);
    head = tail = 0U;
    begin_bus(6U, 0U);
    assert(can_link_ping(&nodes[1].link, 2U, 0U) == CAN_LINK_OK);
    head = tail = 0U; can_link_poll(&nodes[1].link, 10000U, 0U);
    assert(nodes[1].link.peers[2].ping_state == CAN_PING_TIMEOUT && nodes[1].link.peers[2].attempts == 1U);
    assert(nodes[1].send_count == 2U); /* 延迟poll只发当前心跳，不补发历史PING或心跳。 */
    can_link_t untouched = nodes[1].link;
    assert(can_link_init(&nodes[1].link, 0U, 0U, send_port, NULL, NULL) == CAN_LINK_INVALID);
    assert(memcmp(&untouched, &nodes[1].link, sizeof(untouched)) == 0);
    assert(can_link_init(NULL, 1U, 0U, send_port, NULL, NULL) == CAN_LINK_INVALID);
    assert(can_link_init(&untouched, 1U, 0U, NULL, NULL, NULL) == CAN_LINK_INVALID);
    assert(can_link_ping(NULL, 2U, 0U) == CAN_LINK_INVALID);
    assert(can_link_ping(&nodes[1].link, 1U, 0U) == CAN_LINK_INVALID);
    assert(can_link_ping(&nodes[1].link, 0U, 0U) == CAN_LINK_INVALID);
    assert(can_link_send_data(&nodes[1].link, 2U, NULL, 1U) == CAN_LINK_INVALID);
    assert(can_link_send_data(&nodes[1].link, 4U, NULL, 0U) == CAN_LINK_INVALID);
    can_link_on_frame(NULL, NULL, 0U); can_link_poll(NULL, 0U, 0U);
}

int main(void)
{
    test_codec(); test_without_host(); test_host_removal_and_routing(); test_missing_target();
    test_retry_and_reply_matching(); test_local_errors_wrap_and_delayed_poll();
    puts("PASS: shared CAN codec, three-node routing, host absent/unplug/rejoin, independent peers, bounded retry/timeout, reply matching, tick wrap");
    return 0;
}
