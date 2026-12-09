/* 测试实际纯 C 编解码器：固定厂家向量、输入边界、噪声与增量重同步。 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "bsp_ultrasonic_protocol.h"

static const uint8_t request[] = {1, 3, 1, 1, 0, 1, 0xD4, 0x36};
static const uint8_t response[] = {1, 3, 2, 0, 20, 0xB8, 0x4B};
static const uint8_t exception[] = {1, 0x83, 2, 0xC0, 0xF1};

static void test_vectors_and_arguments(void)
{
    uint8_t out[10];
    memset(out, 0xA5, sizeof(out));
    assert(bsp_ultrasonic_crc16(request, 6) == 0x36D4);
    assert(bsp_ultrasonic_crc16(response, 5) == 0x4BB8);
    assert(bsp_ultrasonic_crc16((const uint8_t *)"123456789", 9) == 0x4B37);
    assert(bsp_ultrasonic_crc16(NULL, 0) == 0xFFFF);
    assert(bsp_ultrasonic_crc16(NULL, 1) == 0);
    assert(bsp_ultrasonic_encode_read(1, 0x0101, out + 1, 8) == 8);
    assert(memcmp(out + 1, request, 8) == 0 && out[0] == 0xA5 && out[9] == 0xA5);
    const uint8_t changed[] = {2, 3, 0x12, 0x34, 0, 1};
    assert(bsp_ultrasonic_encode_read(2, 0x1234, out, 8) == 8);
    assert(memcmp(out, changed, 6) == 0);
    assert(((unsigned)out[7] << 8 | out[6]) == bsp_ultrasonic_crc16(changed, 6));
    assert(out[6] != request[6] || out[7] != request[7]);
    for (size_t length = 0; length < 8; ++length) {
        memset(out, 0xA5, sizeof(out));
        assert(bsp_ultrasonic_encode_read(1, 0x0101, out, length) == 0);
        for (size_t i = 0; i < sizeof(out); ++i) { assert(out[i] == 0xA5); }
    }
    assert(bsp_ultrasonic_encode_read(0, 0, out, 8) == 0);
    assert(bsp_ultrasonic_encode_read(248, 0, out, 8) == 0);
    assert(bsp_ultrasonic_encode_read(247, 0xFFFF, out, 8) == 8);
    assert(bsp_ultrasonic_encode_read(1, 0, NULL, 8) == 0);
}

static void reject(const uint8_t *data, size_t size, uint8_t address,
                   bsp_ultrasonic_protocol_status_t expected)
{
    bsp_ultrasonic_reply_t reply = {0xABCD, 0x55};
    assert(bsp_ultrasonic_decode(data, size, address, &reply) == expected);
    assert(reply.distance == 0xABCD && reply.exception_code == 0x55);
}

static void test_decode(void)
{
    bsp_ultrasonic_reply_t reply;
    assert(bsp_ultrasonic_decode(response, sizeof(response), 1, &reply) == BSP_US_PROTO_OK);
    assert(reply.distance == 20 && reply.exception_code == 0);
    assert(bsp_ultrasonic_decode(exception, sizeof(exception), 1, &reply) == BSP_US_PROTO_EXCEPTION);
    assert(reply.distance == 0 && reply.exception_code == 2);
    for (size_t size = 0; size < sizeof(response); ++size) {
        reject(response, size, 1, BSP_US_PROTO_LENGTH);
    }
    reject(response, 8, 1, BSP_US_PROTO_LENGTH); /* 长度先校验，不访问第八字节。 */
    reject(response, 7, 2, BSP_US_PROTO_ADDRESS);
    reject(response, 7, 0, BSP_US_PROTO_ARGUMENT);
    reject(NULL, 7, 1, BSP_US_PROTO_ARGUMENT);
    uint8_t bad[7];
    memcpy(bad, response, 7); bad[1] = 4;
    reject(bad, 7, 1, BSP_US_PROTO_FUNCTION);
    memcpy(bad, response, 7); bad[2] = 4;
    reject(bad, 7, 1, BSP_US_PROTO_BYTE_COUNT);
    memcpy(bad, response, 7); bad[5] ^= 1;
    reject(bad, 7, 1, BSP_US_PROTO_CRC);
    memcpy(bad, exception, 5); bad[4] ^= 1;
    reject(bad, 5, 1, BSP_US_PROTO_CRC);
    assert(bsp_ultrasonic_decode(response, 7, 1, NULL) == BSP_US_PROTO_ARGUMENT);
}

static bsp_ultrasonic_protocol_status_t feed(bsp_ultrasonic_stream_t *stream,
                                            const uint8_t *data, size_t n, uint8_t address)
{
    bsp_ultrasonic_protocol_status_t result = BSP_US_PROTO_MORE;
    bsp_ultrasonic_reply_t reply;
    for (size_t i = 0; i < n; ++i) {
        result = bsp_ultrasonic_stream_feed(stream, data[i], address, &reply);
        assert(stream->length <= BSP_ULTRASONIC_RESPONSE_SIZE);
        if (result == BSP_US_PROTO_OK) { assert(reply.distance == 20); }
    }
    return result;
}

static void test_stream(void)
{
    bsp_ultrasonic_stream_t stream;
    for (size_t split = 1; split < 7; ++split) {
        bsp_ultrasonic_stream_reset(&stream);
        assert(feed(&stream, response, split, 1) == BSP_US_PROTO_MORE);
        assert(feed(&stream, response + split, 7 - split, 1) == BSP_US_PROTO_OK);
    }
    bsp_ultrasonic_stream_reset(&stream);
    const uint8_t noise[] = {0xFF, 0, 0xFF, 2, 3, 0xFF};
    (void)feed(&stream, noise, sizeof(noise), 1);
    assert(feed(&stream, response, 7, 1) == BSP_US_PROTO_OK);
    uint8_t bad[7]; memcpy(bad, response, 7); bad[6] ^= 1;
    assert(feed(&stream, bad, 7, 1) == BSP_US_PROTO_CRC);
    assert(feed(&stream, response, 7, 1) == BSP_US_PROTO_OK);
    assert(feed(&stream, response, 7, 2) == BSP_US_PROTO_ADDRESS);
    assert(feed(&stream, exception, 5, 1) == BSP_US_PROTO_EXCEPTION);
    assert(feed(&stream, response, 7, 1) == BSP_US_PROTO_OK);
    bsp_ultrasonic_stream_reset(&stream);
    (void)feed(&stream, response, 3, 1);
    bsp_ultrasonic_stream_reset(&stream); /* 超时/帧间断开后不能拼接旧半帧。 */
    assert(feed(&stream, response + 3, 4, 1) == BSP_US_PROTO_MORE);
    assert(feed(&stream, response, 7, 1) == BSP_US_PROTO_OK);
    /* 确定性噪声压力：验证有界窗口，以及每段噪声后可找回已知合法帧。 */
    uint32_t random = 0x14725836;
    bsp_ultrasonic_reply_t reply;
    for (unsigned round = 0; round < 1000; ++round) {
        for (unsigned i = 0; i < 31; ++i) {
            random = random * 1664525U + 1013904223U;
            (void)bsp_ultrasonic_stream_feed(&stream, (uint8_t)(random >> 24), 1, &reply);
            assert(stream.length <= 7);
        }
        assert(feed(&stream, response, 7, 1) == BSP_US_PROTO_OK);
    }
}

int main(void)
{
    test_vectors_and_arguments(); test_decode(); test_stream();
    puts("PASS: ultrasonic CRC/vectors, strict decode, short frames, fragmentation, noise/resync");
    return 0;
}
