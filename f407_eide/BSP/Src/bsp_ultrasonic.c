/*
 * 文件说明：五个逻辑探头共用一条 RS485 总线的轮询管理器；默认停止且全部槽禁用。
 * 每轮 process 依次处理传输恢复、TC 确认、接收解析、响应超时、样本过期和下一次请求。
 * 同一时刻只允许一个事务；失败后推进下一启用槽，避免某个无响应设备独占总线。
 * 状态与样本均由同一主循环维护，ISR 只通过 RS485 队列及统计与本模块交换信息。
 */
#include "bsp_ultrasonic.h"
#include "bsp_rs485.h"
#include <string.h>

/* WAIT_IDLE 等待请求间隔及总线静默；WAIT_TX 等待 TC；WAIT_REPLY 等待响应或超时。
 * 全总线只有一个事务；发送完成(TC)后才开始响应计时。 */
typedef enum { WAIT_IDLE = 0, WAIT_TX, WAIT_REPLY } transaction_state_t;
static bsp_ultrasonic_config_t s_config; /* configure 整体复制，运行中不接受修改。 */
static bsp_ultrasonic_sample_t s_samples[BSP_ULTRASONIC_CHANNELS]; /* 按槽保存，不按总线地址直接索引。 */
static bsp_ultrasonic_stream_t s_stream; /* 当前事务的有限长度解析窗口。 */
static transaction_state_t s_state;
/* requested 约束全总线请求间隔；have_byte 表示当前响应已收到字节，可检查帧内间断。 */
static bool s_initialized, s_running, s_requested, s_have_byte;
static size_t s_channel; /* 当前正在处理或下一次要请求的启用槽，范围 0..4。 */
/* sequence 保存 RS485 累计计数快照，通过变化检测发送完成或传输故障，而不是事务 ID。 */
static uint32_t s_last_request_ms, s_tx_sequence, s_fault_sequence;
static uint32_t s_reply_since_ms, s_byte_ms; /* 当前请求的 TC 时刻、上一响应字节的到达时刻。 */

/* 主循环取 now 后 ISR 仍可能更新到达 tick；排除这种轻微的未来时间戳。 */
static bool elapsed(uint32_t now, uint32_t since, uint32_t duration)
{
    const uint32_t age = now - since;
    return age <= INT32_MAX && age >= duration;
}

/* 复位事务上下文，保证重新初始化/配置/启动不会继承半帧或旧发送间隔。 */
static void reset_transaction(uint32_t now)
{
    s_state = WAIT_IDLE; s_requested = false; s_have_byte = false;
    s_last_request_ms = now;
    bsp_ultrasonic_stream_reset(&s_stream);
}

/** 只填写可供调用者核对的候选值；零初始化使 protocol_confirmed 和全部 enabled 保持 false。 */
void bsp_ultrasonic_candidate_config(bsp_ultrasonic_config_t *config)
{
    if (config == NULL) { return; }
    *config = (bsp_ultrasonic_config_t){0};
    for (size_t i = 0U; i < BSP_ULTRASONIC_CHANNELS; ++i) { config->devices[i].address = (uint8_t)(i + 1U); }
    config->distance_register = 0x0101U;
    /* 仅为软件初始候选值，500ms 来自参考例程，不是厂家最小测量周期。 */
    config->response_timeout_ms = 150U;
    config->request_interval_ms = 500U;
    config->stale_after_ms = 5000U;
}

/* 功能：清逐路数据并映射配置；前提：管理器已停止，主循环；无阻塞。 */
static void reset_samples(void)
{
    memset(s_samples, 0, sizeof(s_samples));
    for (size_t i = 0U; i < BSP_ULTRASONIC_CHANNELS; ++i) {
        s_samples[i].address = s_config.devices[i].address;
        s_samples[i].enabled = s_config.devices[i].enabled;
    }
}

/** 恢复默认停止状态；重复调用先取消旧事务，再清除原配置与样本。 */
void bsp_ultrasonic_init(uint32_t now)
{
    if (s_initialized) { bsp_ultrasonic_stop(); }
    bsp_ultrasonic_candidate_config(&s_config);
    reset_samples();
    s_initialized = true; s_running = false;
    reset_transaction(now);
}

/** 先校验完整配置再替换；运行中禁止改地址或时间参数，防止响应与请求配置错配。 */
bsp_ultrasonic_status_t bsp_ultrasonic_configure(const bsp_ultrasonic_config_t *config, uint32_t now)
{
    if (!s_initialized || config == NULL) { return BSP_ULTRASONIC_ARGUMENT; }
    if (s_running) { return BSP_ULTRASONIC_BUSY; }
    if (config->response_timeout_ms == 0U || config->response_timeout_ms > INT32_MAX ||
        config->request_interval_ms == 0U || config->request_interval_ms > INT32_MAX ||
        config->stale_after_ms == 0U || config->stale_after_ms > INT32_MAX) { return BSP_ULTRASONIC_ARGUMENT; }
    for (size_t i = 0U; i < BSP_ULTRASONIC_CHANNELS; ++i) {
        if (config->devices[i].address == 0U || config->devices[i].address > 247U) { return BSP_ULTRASONIC_ARGUMENT; }
        /* 所有槽的地址都须合法；只对同时启用的槽要求唯一，禁用槽不会参加轮询。 */
        for (size_t j = 0U; j < i; ++j) {
            if (config->devices[i].enabled && config->devices[j].enabled &&
                config->devices[i].address == config->devices[j].address) { return BSP_ULTRASONIC_ARGUMENT; }
        }
    }
    s_config = *config;
    reset_samples(); reset_transaction(now);
    return BSP_ULTRASONIC_OK;
}

/** 检查协议确认和启用槽，只开启轮询许可；真正发送仍由 process 等待传输层就绪后执行。 */
bsp_ultrasonic_status_t bsp_ultrasonic_start(uint32_t now)
{
    if (!s_initialized) { return BSP_ULTRASONIC_ARGUMENT; }
    if (s_running) { return BSP_ULTRASONIC_BUSY; }
    if (!s_config.protocol_confirmed) { return BSP_ULTRASONIC_UNCONFIRMED; }
    size_t first = 0U;
    while (first < BSP_ULTRASONIC_CHANNELS && !s_config.devices[first].enabled) { ++first; }
    if (first == BSP_ULTRASONIC_CHANNELS) { return BSP_ULTRASONIC_NO_DEVICE; }
    bsp_rs485_stats_t stats;
    bsp_rs485_get_stats(&stats);
    s_fault_sequence = stats.fault_count;
    reset_transaction(now); s_channel = first; s_running = true;
    return BSP_ULTRASONIC_OK;
}

/** 停止许可、使历史读数失效并取消总线事务；保留距离、时间戳及统计供诊断。 */
void bsp_ultrasonic_stop(void)
{
    if (!s_initialized) { return; }
    s_running = false; s_state = WAIT_IDLE;
    for (size_t i = 0U; i < BSP_ULTRASONIC_CHANNELS; ++i) {
        s_samples[i].valid = false;
        if (s_samples[i].enabled) { s_samples[i].last_result = BSP_ULTRASONIC_STOPPED; }
    }
    bsp_ultrasonic_stream_reset(&s_stream);
    bsp_rs485_abort();
}

/* 功能：结束本路并推进下一个启用槽；参数：本次结果；前提：运行中、主循环；无阻塞。 */
static void finish(bsp_ultrasonic_result_t result)
{
    s_samples[s_channel].last_result = result;
    s_samples[s_channel].valid = result == BSP_ULTRASONIC_SAMPLE_OK && !s_samples[s_channel].stale;
    /* start 已保证至少一槽启用，运行中又禁止改配置，因此此循环一定能找到启用槽。 */
    do { s_channel = (s_channel + 1U) % BSP_ULTRASONIC_CHANNELS; } while (!s_config.devices[s_channel].enabled);
    s_state = WAIT_IDLE;
    bsp_ultrasonic_stream_reset(&s_stream);
}

/* 功能：锁存过期状态，防止很久未更新的旧读数在完整 tick 周期后再次变有效。
 * 参数：当前 tick；前提：调度间隔 <2^31ms，主循环；无阻塞。 */
static void expire(uint32_t now)
{
    for (size_t i = 0U; i < BSP_ULTRASONIC_CHANNELS; ++i) {
        bsp_ultrasonic_sample_t *sample = &s_samples[i];
        if (sample->has_sample && elapsed(now, sample->updated_ms, s_config.stale_after_ms)) {
            sample->stale = true; sample->valid = false;
        }
    }
}

/** 单步推进状态机；每次消费有上限、最多启动一个请求，不等待设备响应。 */
void bsp_ultrasonic_process(uint32_t now)
{
    if (!s_initialized) { return; }
    /* 即使管理器停止也服务 UART 恢复；停止只禁止协议请求，不关闭底层接收。 */
    bsp_rs485_process(now);
    bsp_rs485_stats_t stats;
    bsp_rs485_get_stats(&stats);
    /* 故障意味着字节流可能不完整；若已有在途事务，结束它并转到下一槽。 */
    if (stats.fault_count != s_fault_sequence) {
        s_fault_sequence = stats.fault_count;
        if (s_running && s_state != WAIT_IDLE) {
            ++s_samples[s_channel].communication_errors;
            finish(BSP_ULTRASONIC_COMM_ERROR);
        }
    }
    /* 从最后停止位完成计时，避免把请求自身的串行发送时间算入设备响应期限。 */
    if (s_running && s_state == WAIT_TX && stats.tx_complete_count != s_tx_sequence) {
        s_state = WAIT_REPLY; s_reply_since_ms = stats.last_tx_complete_ms; s_have_byte = false;
    }

    bsp_rs485_rx_byte_t byte;
    /* TC/RX 中断可能发生在上面的统计快照之后；WAIT_TX 时保留队列，下一轮确认 TC 后再解析。
     * 否则本轮旧快照会把已经到达的响应误当作事务外噪声丢弃。 */
    for (size_t n = 0U; n < BSP_RS485_RX_CAPACITY &&
         (!s_running || s_state != WAIT_TX) && bsp_rs485_receive(&byte); ++n) {
        if (!s_running || s_state != WAIT_REPLY) { continue; }
        /* 接收时间戳判定，不因主循环稍迟消费而丢弃及时到达的完整响应；TC 前或超时字节不参与。 */
        if ((uint32_t)(byte.received_ms - s_reply_since_ms) >= s_config.response_timeout_ms) { continue; }
        if (s_have_byte && elapsed(byte.received_ms, s_byte_ms, BSP_RS485_FRAME_GAP_MS)) {
            /* 字节间隔已跨帧，丢弃上一半帧；当前字节作为新窗口的起点继续参与解析。 */
            bsp_ultrasonic_stream_reset(&s_stream);
        }
        s_have_byte = true; s_byte_ms = byte.received_ms;
        bsp_ultrasonic_reply_t reply;
        const bsp_ultrasonic_protocol_status_t result = bsp_ultrasonic_stream_feed(
            &s_stream, byte.data, s_config.devices[s_channel].address, &reply);
        bsp_ultrasonic_sample_t *sample = &s_samples[s_channel];
        if (result == BSP_US_PROTO_OK) {
            sample->distance_raw = reply.distance; sample->updated_ms = byte.received_ms;
            sample->has_sample = true; sample->stale = false; ++sample->success_count;
            finish(BSP_ULTRASONIC_SAMPLE_OK);
        } else if (result == BSP_US_PROTO_EXCEPTION) {
            sample->exception_code = reply.exception_code;
            finish(BSP_ULTRASONIC_EXCEPTION);
        } else if (result != BSP_US_PROTO_MORE) {
            /* 坏候选帧只计诊断错误，保留本次响应期限，允许后续合法帧重新同步。 */
            ++sample->protocol_errors; sample->last_protocol_error = result;
        }
    }
    /* 先消费已到达队列，再按 now 检查超时，避免主循环延迟把及时到达的完整帧判为失败。 */
    if (s_running && s_state == WAIT_REPLY && elapsed(now, s_reply_since_ms, s_config.response_timeout_ms)) {
        ++s_samples[s_channel].timeout_count;
        finish(BSP_ULTRASONIC_TIMEOUT);
    }
    expire(now);
    /* 请求起点只由主循环写入；到期后解除限制，不让长期噪声后的旧起点重新阻塞发送。 */
    if (s_requested && (uint32_t)(now - s_last_request_ms) >= s_config.request_interval_ms) {
        s_requested = false;
    }
    if (!s_running || s_state != WAIT_IDLE || stats.state != BSP_RS485_RECEIVING ||
        !stats.bus_idle || s_requested) { return; }

    uint8_t request[BSP_ULTRASONIC_REQUEST_SIZE];
    const size_t length = bsp_ultrasonic_encode_read(s_config.devices[s_channel].address,
                                                    s_config.distance_register, request, sizeof(request));
    /* 必须先保存 TC 序号，避免 send 返回前 ISR 已完成而漏记本次发送。 */
    s_tx_sequence = stats.tx_complete_count;
    const bsp_rs485_status_t sent = bsp_rs485_send(request, length, now);
    /* BUSY 表示尚未接受请求：不推进槽号、不使旧样本失效，留到后续调度再次尝试。 */
    if (sent == BSP_RS485_BUSY) { return; }
    s_samples[s_channel].valid = false; s_samples[s_channel].exception_code = 0U;
    s_last_request_ms = now; s_requested = true;
    if (sent != BSP_RS485_OK) {
        ++s_samples[s_channel].communication_errors; finish(BSP_ULTRASONIC_COMM_ERROR);
        return;
    }
    s_samples[s_channel].last_result = BSP_ULTRASONIC_PENDING;
    s_state = WAIT_TX; bsp_ultrasonic_stream_reset(&s_stream);
}

/** 读取前更新过期标志；返回 true 只表示成功取得快照，使用距离仍须检查 sample->valid。 */
bool bsp_ultrasonic_get(size_t channel, uint32_t now, bsp_ultrasonic_sample_t *sample)
{
    if (!s_initialized || channel >= BSP_ULTRASONIC_CHANNELS || sample == NULL) { return false; }
    expire(now);
    *sample = s_samples[channel];
    /* age 只在返回副本中生成；很旧的样本以 stale 为准，不试图从单个 32 位 tick 还原总时长。 */
    const uint32_t age = now - sample->updated_ms;
    if (!sample->has_sample) { sample->age_ms = 0U; }
    else if (age <= INT32_MAX) { sample->age_ms = age; }
    else { sample->age_ms = sample->stale ? UINT32_MAX : 0U; }
    return true;
}
