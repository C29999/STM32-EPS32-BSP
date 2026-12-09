/*
 * 文件说明：候选读单寄存器协议的纯 C 实现，不访问 HAL 或串口。
 * 请求布局：地址 | 03 | 寄存器高/低字节 | 数量 00 01 | CRC 低/高字节。
 * 正常响应：地址 | 03 | 字节数 02 | 距离高/低字节 | CRC 低/高字节，共 7 字节。
 * 异常响应：地址 | 83 | 异常码 | CRC 低/高字节，共 5 字节；不生成有效距离。
 * 流解析只负责从字节中寻找候选帧，帧间静默和响应期限由上层管理器处理。
 */
#include "bsp_ultrasonic_protocol.h"
#include <string.h>

/** 按低位先行方式计算 CRC，初值 0xFFFF；返回数值，编码器再拆成线路字节序。 */
uint16_t bsp_ultrasonic_crc16(const uint8_t *data, size_t length)
{
    uint16_t crc = 0xFFFFU;
    if (data == NULL && length != 0U) { return 0U; }
    for (size_t i = 0U; i < length; ++i) {
        crc ^= data[i];
        /* 每输入一个字节处理 8 位；最低位为 1 时异或反向多项式 0xA001。 */
        for (unsigned bit = 0U; bit < 8U; ++bit) {
            crc = (crc & 1U) != 0U ? (uint16_t)((crc >> 1) ^ 0xA001U) : (uint16_t)(crc >> 1);
        }
    }
    return crc;
}

/** 只编码单播读取一个寄存器的请求；先检查容量，失败不写入输出区。 */
size_t bsp_ultrasonic_encode_read(uint8_t address, uint16_t reg, uint8_t *out, size_t capacity)
{
    if (out == NULL || capacity < BSP_ULTRASONIC_REQUEST_SIZE || address == 0U || address > 247U) {
        return 0U;
    }
    out[0] = address; out[1] = 0x03U;
    out[2] = (uint8_t)(reg >> 8); out[3] = (uint8_t)reg;
    out[4] = 0U; out[5] = 1U;
    const uint16_t crc = bsp_ultrasonic_crc16(out, 6U);
    out[6] = (uint8_t)crc; out[7] = (uint8_t)(crc >> 8);
    return BSP_ULTRASONIC_REQUEST_SIZE;
}

/** 校验顺序为参数、长度、地址、功能码、字节数和 CRC；全部通过后才写 reply。 */
bsp_ultrasonic_protocol_status_t bsp_ultrasonic_decode(const uint8_t *frame, size_t length,
                                                     uint8_t address, bsp_ultrasonic_reply_t *reply)
{
    if (frame == NULL || reply == NULL || address == 0U || address > 247U) { return BSP_US_PROTO_ARGUMENT; }
    /* 先确认最短帧长，之后才读取地址、功能码和 CRC 字段。 */
    if (length < 5U) { return BSP_US_PROTO_LENGTH; }
    if (frame[0] != address) { return BSP_US_PROTO_ADDRESS; }
    if (frame[1] != 0x03U && frame[1] != 0x83U) { return BSP_US_PROTO_FUNCTION; }
    const size_t expected = frame[1] == 0x83U ? 5U : BSP_ULTRASONIC_RESPONSE_SIZE;
    if (length != expected) { return BSP_US_PROTO_LENGTH; }
    if (frame[1] == 0x03U && frame[2] != 2U) { return BSP_US_PROTO_BYTE_COUNT; }
    const uint16_t crc = bsp_ultrasonic_crc16(frame, length - 2U);
    if (frame[length - 2U] != (uint8_t)crc || frame[length - 1U] != (uint8_t)(crc >> 8)) {
        return BSP_US_PROTO_CRC;
    }
    /* 清零另一类响应不用的字段：正常帧异常码为零，异常帧距离为零但不可当作测量值。 */
    *reply = (bsp_ultrasonic_reply_t){0};
    if (frame[1] == 0x83U) {
        reply->exception_code = frame[2];
        return BSP_US_PROTO_EXCEPTION;
    }
    reply->distance = (uint16_t)(((uint16_t)frame[3] << 8) | frame[4]);
    return BSP_US_PROTO_OK;
}

/** 只复位有效长度即可丢弃旧窗口；旧数组内容不会在 length 之外参与后续解析。 */
void bsp_ultrasonic_stream_reset(bsp_ultrasonic_stream_t *stream)
{
    if (stream != NULL) { stream->length = 0U; }
}

/** 每次加入一个字节，尝试以它为末尾的正常/异常帧；无需调用方先定位帧头。 */
bsp_ultrasonic_protocol_status_t bsp_ultrasonic_stream_feed(bsp_ultrasonic_stream_t *stream,
                                                          uint8_t byte, uint8_t address,
                                                          bsp_ultrasonic_reply_t *reply)
{
    if (stream == NULL || reply == NULL || address == 0U || address > 247U) { return BSP_US_PROTO_ARGUMENT; }
    if (stream->length >= sizeof(stream->bytes)) {
        /* 窗口固定为最大响应长度；新字节到来时滑掉最老字节，内存与单次工作量都有界。 */
        memmove(stream->bytes, stream->bytes + 1, sizeof(stream->bytes) - 1U);
        stream->length = sizeof(stream->bytes) - 1U;
    }
    stream->bytes[stream->length++] = byte;
    /* 检查当前字节结尾的两个候选长度。坏帧保留窗口，允许重叠帧和噪声后重新同步。 */
    const size_t sizes[] = {BSP_ULTRASONIC_RESPONSE_SIZE, 5U};
    for (size_t i = 0U; i < 2U; ++i) {
        const size_t n = sizes[i];
        if (stream->length < n) { continue; }
        const uint8_t *frame = stream->bytes + stream->length - n;
        if (frame[0] == 0U || frame[0] > 247U || frame[1] != (n == 5U ? 0x83U : 0x03U)) { continue; }
        const uint16_t crc = bsp_ultrasonic_crc16(frame, n - 2U);
        const int crc_ok = frame[n - 2U] == (uint8_t)crc && frame[n - 1U] == (uint8_t)(crc >> 8);
        /* 非目标地址且 CRC 错误通常只是噪声，不报告地址错误；CRC 正确的其他设备帧
         * 交给 decode 返回 ADDRESS，供上层统计，却不会被当作当前设备的距离。 */
        if (frame[0] != address && !crc_ok) { continue; }
        const bsp_ultrasonic_protocol_status_t status = bsp_ultrasonic_decode(frame, n, address, reply);
        if (status == BSP_US_PROTO_OK || status == BSP_US_PROTO_EXCEPTION) { stream->length = 0U; }
        return status;
    }
    return BSP_US_PROTO_MORE;
}
