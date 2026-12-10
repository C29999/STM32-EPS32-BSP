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

/**
 * @brief 计算 CRC16/Modbus 数值，不转换成线路字节序。
 * @param data 至少 length 字节的可读区；仅 length=0 时允许为空。
 * @param length 输入字节数，不包含将要追加的 CRC。
 * @return CRC 数值；空输入返回初值 0xFFFF，非法空指针返回 0。
 * @note 无 HAL 依赖、无等待、可重入；0 也可能是合法 CRC，不能把返回值当参数校验状态。
 */
uint16_t bsp_ultrasonic_crc16(const uint8_t *data, size_t length);
/**
 * @brief 编码功能 0x03、数量为一个寄存器的单播读取请求。
 * @param address 从站地址，范围 1..247；不接受广播地址 0。
 * @param reg 16 位寄存器地址，按高字节在前写入。
 * @param out 非空可写区，成功写入 8 字节，失败不改写。
 * @param capacity out 的可写容量，至少 BSP_ULTRASONIC_REQUEST_SIZE。
 * @return 成功为 8，参数非法为 0；CRC 按低字节在前追加。
 * @note 可重入，只编码不发送，不检查实际探头是否支持该寄存器。
 */
size_t bsp_ultrasonic_encode_read(uint8_t address, uint16_t reg, uint8_t *out, size_t capacity);
/**
 * @brief 校验一帧完整响应的长度、地址、功能码、字节数和 CRC。
 * @param frame 非空可读帧；正常 0x03 响应为 7 字节，0x83 异常响应为 5 字节。
 * @param length 实际帧长，不能包含下一帧或额外填充字节。
 * @param address 预期从站地址，范围 1..247。
 * @param reply 非空输出；仅 OK/EXCEPTION 写入，其余结果保持原值。
 * @return OK、EXCEPTION 或相应参数/校验错误；本接口不返回 MORE。
 * @note 正常响应将 exception_code 清零；异常响应将 distance 清零但不产生有效距离。
 *       无等待、可重入；距离单位与特殊值语义仍由实际设备协议决定。
 */
bsp_ultrasonic_protocol_status_t bsp_ultrasonic_decode(const uint8_t *frame, size_t length,
                                                     uint8_t address, bsp_ultrasonic_reply_t *reply);
/**
 * @brief 丢弃流解析器中已有的有效字节窗口。
 * @param stream 调用方持有的解析器实例；空指针时无操作。
 * @pre 同一实例不能并发访问；首次 feed 前必须 reset。
 * @return 无；仅清有效长度，不擦除 bytes 数组内容。
 * @note 在新事务开始、帧间断开或事务超时时调用，不访问串口或修改 reply。
 */
void bsp_ultrasonic_stream_reset(bsp_ultrasonic_stream_t *stream);
/**
 * @brief 向有限滑动窗口输入一个字节，尝试识别以该字节结尾的正常或异常响应。
 * @param stream 非空、已 reset 的解析器实例，状态保留到下次 feed。
 * @param byte 新到达的一个字节；到达时序和超时由上层管理。
 * @param address 当前事务预期的从站地址，范围 1..247。
 * @param reply 非空输出；仅 OK/EXCEPTION 写入，其余结果保持原值。
 * @pre 同一主循环独占该实例；一笔事务内不切换预期地址。
 * @return MORE 表示尚无完整候选帧；OK/EXCEPTION 表示完整响应；其余为参数或校验错误。
 * @note 成功或设备异常时清空窗口，坏候选帧保留窗口供后续字节重新同步。
 *       MORE 也可能是噪声，不能因此延长事务期限；无等待，不发起重试。
 */
bsp_ultrasonic_protocol_status_t bsp_ultrasonic_stream_feed(bsp_ultrasonic_stream_t *stream,
                                                          uint8_t byte, uint8_t address,
                                                          bsp_ultrasonic_reply_t *reply);
#ifdef __cplusplus
}
#endif
#endif /* BSP_ULTRASONIC_PROTOCOL_H */
