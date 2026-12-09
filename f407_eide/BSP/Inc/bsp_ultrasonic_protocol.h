/*********************************************************************************************************************
 * 文件名称：bsp_ultrasonic_protocol.h
 * 文件说明：超声波候选 Modbus 读单寄存器协议，提供不依赖 HAL 的纯 C 编码和增量解析。
 *
 * 主要功能：CRC16/Modbus、03 请求编码、严格响应校验、7 字节滑动窗口重同步及 83 异常响应识别。
 * 硬件资源：无；本层不操作串口、GPIO 或声学测量。来源为厂家合集 examples/modbus/modbus.ino。
 * 依赖关系：仅 C 标准头文件；地址和寄存器由调用方提供，不认定实际水下探头支持该协议。
 * 初始化顺序：使用流解析前调用 bsp_ultrasonic_stream_reset；编码/单帧解码无需初始化。
 * 使用方法：编码后交给 RS485 层；逐字节 feed，MORE 表示继续等待，OK/EXCEPTION 表示完整响应。
 * 注意事项：仅支持功能码 03、数量 1、两字节大端距离；示例毫米单位须待厂家确认。
 *           流解析器只保留有限窗口，不代替总线静默间隔和事务超时；实例由同一主循环独占。
 * 修改方式：不同探头协议应单独核对和扩展，不添加未经手册确认的改址、模式或触发测量命令。
 *********************************************************************************************************************/
#ifndef BSP_ULTRASONIC_PROTOCOL_H
#define BSP_ULTRASONIC_PROTOCOL_H
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BSP_ULTRASONIC_REQUEST_SIZE 8U /* 地址、03、寄存器、数量 1、低字节在前的 CRC。 */
#define BSP_ULTRASONIC_RESPONSE_SIZE 7U /* 正常读一个寄存器的固定长度。 */

/* MORE 不表示错误；EXCEPTION 是 CRC 正确的设备异常响应。 */
typedef enum {
    BSP_US_PROTO_MORE = 0, BSP_US_PROTO_OK, BSP_US_PROTO_EXCEPTION,
    BSP_US_PROTO_LENGTH, BSP_US_PROTO_ADDRESS, BSP_US_PROTO_FUNCTION,
    BSP_US_PROTO_BYTE_COUNT, BSP_US_PROTO_CRC, BSP_US_PROTO_ARGUMENT
} bsp_ultrasonic_protocol_status_t;

typedef struct {
    uint16_t distance; /* 协议原始距离字段；候选配置按毫米解释。 */
    uint8_t exception_code; /* 83 响应的异常码；正常响应为 0。 */
} bsp_ultrasonic_reply_t;

typedef struct {
    uint8_t bytes[BSP_ULTRASONIC_RESPONSE_SIZE]; /* 最近到达的字节窗口；只使用前 length 个元素。 */
    size_t length; /* 窗口长度，不超过数组容量。 */
} bsp_ultrasonic_stream_t;

/** 功能：计算 CRC；参数：data/length 为可读区，空指针仅允许 length=0。
 * 返回：CRC（不含线路字节序转换），非法指针返回 0；前提：区间有效。纯函数，无阻塞，可重入。 */
uint16_t bsp_ultrasonic_crc16(const uint8_t *data, size_t length);
/** 功能：编码 03/单寄存器请求；参数：地址 1..247、寄存器、输出区/容量。
 * 返回：成功 8，非法参数 0；前提：输出区可写。无阻塞，可重入，不发送数据。 */
size_t bsp_ultrasonic_encode_read(uint8_t address, uint16_t reg, uint8_t *out, size_t capacity);
/** 功能：严格检查完整响应；参数：实际帧/长度、预期地址、输出结果。
 * 返回：具体校验结果；仅 OK/EXCEPTION 写结果；前提：输入可读、输出可写。无阻塞，可重入。 */
bsp_ultrasonic_protocol_status_t bsp_ultrasonic_decode(const uint8_t *frame, size_t length,
                                                     uint8_t address, bsp_ultrasonic_reply_t *reply);
/** 功能：清解析窗口；参数：stream 实例；返回：无；前提：非空，同一实例无并发访问。
 * 无阻塞；应在事务开始、帧间断开或超时时由主循环调用。 */
void bsp_ultrasonic_stream_reset(bsp_ultrasonic_stream_t *stream);
/** 功能：输入一个字节并寻找完整响应；参数：实例、字节、预期地址、输出结果。
 * 返回：MORE、完整帧或校验错误；错误后继续滑动寻找下一帧。
 * 前提：已 reset，同一主循环独占实例；无阻塞。错误地址的完整合法帧不会成为有效距离。 */
bsp_ultrasonic_protocol_status_t bsp_ultrasonic_stream_feed(bsp_ultrasonic_stream_t *stream,
                                                          uint8_t byte, uint8_t address,
                                                          bsp_ultrasonic_reply_t *reply);
#ifdef __cplusplus
}
#endif
#endif /* BSP_ULTRASONIC_PROTOCOL_H */
