/*********************************************************************************************************************
 * 文件名称：bsp_can.h
 * 文件说明：STM32F407 CAN1 板级驱动，封装经典 CAN 帧收发、接收缓存和通信诊断。
 * 硬件连接：PD0/CAN_RX、PD1/CAN_TX → U6 SN65HVD230 → 公共 CAN_H/CAN_L；RS 由 0Ω 接地。
 *
 * 功能说明：
 *   支持 11 位标准 ID、29 位扩展 ID、数据帧和远程帧，DLC 为 0..8；不支持 CAN FD。
 *   发送只提交硬件邮箱；接收由 FIFO0 中断搬入 64 帧软件队列，主循环按顺序取出。
 *   队列满丢弃新帧并计数；硬件溢出统计事件次数，无法还原实际丢帧数。
 *
 * 依赖与初始化：
 *   HAL_Init → SystemClock_Config → MX_CAN1_Init → bsp_can_init（由 bsp_board_init 调用）。
 *   CubeMX 维护 PD0/PD1 AF9、CAN1 TX/RX0/SCE 中断及位时序；回调通过 bsp_can_irq.h 转发。
 *   当前 PCLK1=16MHz，预分频2、BS1=13、BS2=2、SJW=1，500kbit/s，采样点87.5%。
 *   过滤器 bank0 全接收至 FIFO0，CAN2 分界 bank14；今后启用 CAN2 时统一分配过滤器。
 *
 * 使用方法：
 *   构造 bsp_can_frame_t 后调用 bsp_can_send；OK 仅表示入邮箱，用 tx_completed 确认总线发送完成。
 *   周期调用 bsp_can_receive 直到 EMPTY，或按应用预算限量读取；get_stats 获取一致的诊断快照。
 *   init/process/send/receive/get_stats 均仅供裸机主循环调用，不支持 RTOS 多任务并发及 ISR 调用。
 *
 * 限制与恢复：
 *   自动重发开启，适应多个节点竞争；process在邮箱等待超过100ms后请求取消，不等待取消完成。
 *   须频繁调用process；CPU停机或主循环阻塞会推迟取消，不能作为硬实时期限。不承诺应用送达。
 *   ABOM 开启，bus-off 由控制器等待总线恢复；bus_off 是当前 ESR 状态，error_history 是历史。
 *   其他节点未在线时CAN初始化仍可成功，不能把started当作连通或指定对端已收到。启动失败由 process 定期重试。
 *   初始化成功后再次 init 为无操作，不清队列或统计。无动态分配；计数器自然回绕。
 *   BSP独占 hcan1；运行中不得绕过BSP调用 HAL_CAN_Stop/DeInit 或重新配置过滤器/通知。
 *   收发/快照使用短临界区并恢复原 PRIMASK；主循环必须及时消费，64 帧不保证满负载不丢包。
 *********************************************************************************************************************/
#ifndef BSP_CAN_H
#define BSP_CAN_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BSP_CAN_RX_CAPACITY 64U /* 接收软件队列的可用帧数。 */
#define BSP_CAN_BITRATE 500000U /* 与 .ioc 的 CAN1 位时序同步维护，单位 bit/s。 */
#define BSP_CAN_START_RETRY_MS 1000U /* 从上次启动失败结束时计时。 */
#define BSP_CAN_TX_TIMEOUT_MS 100U /* 从提交计时，到期后的下一次process请求取消；包括重发与仲裁等待。 */

typedef enum {
    BSP_CAN_OK = 0,           /* 本次 API 操作成功；send 仅表示已提交邮箱。 */
    BSP_CAN_INVALID_ARGUMENT, /* 空指针，或 ID/DLC 超出经典 CAN 范围。 */
    BSP_CAN_NOT_READY,        /* CAN BSP 尚未成功启动。 */
    BSP_CAN_BUSY,             /* 三个发送邮箱均被占用，可在后续主循环重试。 */
    BSP_CAN_EMPTY,            /* 接收软件队列为空；输出帧保持原值。 */
    BSP_CAN_BUS_OFF,          /* 控制器当前处于 bus-off，拒绝提交发送。 */
    BSP_CAN_HAL_ERROR         /* HAL 配置、启动或发送调用失败，详情见错误统计。 */
} bsp_can_status_t;

typedef struct {
    uint32_t id;             /* 原始数值 ID，不含 IDE/RTR 标志。 */
    bool extended;           /* false=标准 ID，true=扩展 ID。 */
    bool remote;             /* true=远程帧；DLC 表示请求长度，不含有效数据。 */
    uint8_t dlc;             /* 数据长度/请求长度 0..8。 */
    uint8_t data[8];         /* 远程帧及接收帧 DLC 以外的字节清零。 */
    uint32_t timestamp_ms;   /* 接收中断软件时间，非总线硬件时间戳；发送忽略。 */
} bsp_can_frame_t;

typedef struct {
    uint32_t tx_submitted;   /* 已进入硬件邮箱，不等于发送成功。 */
    uint32_t tx_completed;   /* 硬件 TXOK 回调次数。 */
    uint32_t tx_failed;      /* 邮箱仲裁失败或传输错误的完成次数。 */
    uint32_t tx_aborted;     /* 硬件发送取消完成次数。 */
    uint32_t tx_busy;        /* 邮箱满导致的提交拒绝次数。 */
    uint32_t tx_timeout_requests; /* 超时取消请求次数；可能与发送完成竞争，不等于实际取消次数。 */
    uint32_t rx_received;    /* 成功读取的有效帧数，包含软件队列满时丢弃的帧。 */
    uint32_t rx_dropped;     /* 软件队列满丢弃的新帧数。 */
    uint32_t rx_overruns;    /* FIFO0 硬件溢出事件数。 */
    uint32_t rx_invalid;     /* HAL 返回的异常 ID/IDE/RTR/DLC 帧数。 */
    uint32_t rx_hal_errors;  /* FIFO 读取失败次数。 */
    uint32_t error_events;   /* HAL 错误回调次数。 */
    uint32_t last_error;     /* 最近一次 HAL 错误位掩码；成功时不清空。 */
    uint32_t error_history;  /* 累计 HAL 错误位掩码。 */
    uint32_t rx_queued;      /* 快照时的软件队列深度。 */
    uint32_t esr;            /* 当前 CAN ESR，便于调试 TEC/REC/LEC。 */
    bool started;           /* 本驱动已启动 CAN 并启用通知。 */
    bool bus_off;           /* 当前 ESR.BOFF，硬件自动恢复后为 false。 */
} bsp_can_stats_t;

/**
 * @brief 配置全接收过滤器、启动 CAN1 并启用 HAL 通知。
 * @pre MX_CAN1_Init 已完成；仅在启动阶段由主循环调用。
 * @return BSP_CAN_OK 或 BSP_CAN_HAL_ERROR；不检测对端是否在线。
 * @note 成功后重复调用不清队列、统计或邮箱跟踪状态。初始化失败时记录 HAL 错误，
 *       后续 process 使用既有外设配置重新初始化、过滤和启动。
 */
bsp_can_status_t bsp_can_init(void);
/**
 * @brief 检查三个发送邮箱，清理已完成的跟踪项，并为超时项请求异步取消。
 * @pre 仅主循环频繁调用，HAL tick 和 CAN 中断正常运行。首次 init 前无操作。
 * @return 无。
 * @note 不等待 ACK 或取消完成，不消费接收队列。App 的 app_can_comm_process 已调用本接口。
 *       启动失败每隔 BSP_CAN_START_RETRY_MS 重试，HAL 模式切换可能等待硬件应答。
 *       tx_timeout_requests 记录请求次数，实际取消结果由 tx_aborted 统计。
 */
void bsp_can_process(void);
/**
 * @brief 非阻塞提交一帧到硬件发送邮箱。
 * @param frame 非空输入；标准 ID 为 0..0x7FF，扩展 ID 为 0..0x1FFFFFFF，DLC 为 0..8。
 * @pre init 成功；仅主循环调用，BSP 独占 hcan1。
 * @return OK、INVALID_ARGUMENT、NOT_READY、BUSY、BUS_OFF 或 HAL_ERROR。
 * @note 返回前已复制必要的帧头和负载，调用方可立即复用 frame；timestamp_ms 被忽略。
 *       远程帧只使用 ID/DLC，不发送 data。OK 表示提交成功，应用送达须由上层协议确认。
 */
bsp_can_status_t bsp_can_send(const bsp_can_frame_t *frame);
/**
 * @brief 从软件接收队列取出最早到达的一帧。
 * @param frame 非空输出；仅返回 OK 时覆盖整个结构，其余情况保持原值。
 * @pre 仅主循环调用；不等待新帧，可按本轮工作预算重复调用。
 * @return OK、EMPTY、NOT_READY 或 INVALID_ARGUMENT。
 * @note timestamp_ms 是 ISR 取出硬件帧时的 tick；接收帧 DLC 之外的数据字节为零。
 */
bsp_can_status_t bsp_can_receive(bsp_can_frame_t *frame);
/**
 * @brief 复制累计统计、队列深度和当前总线状态。
 * @param stats 非空输出；成功覆盖整个结构，不清除内部统计或历史错误位。
 * @pre 仅主循环调用；允许初始化前或初始化失败后读取。
 * @return OK 或 INVALID_ARGUMENT；未启动时 started=false、esr=0、bus_off=false。
 * @note 快照使用短临界区；started 只说明本驱动启动状态，不能据此判断某个节点在线。
 */
bsp_can_status_t bsp_can_get_stats(bsp_can_stats_t *stats);

#ifdef __cplusplus
}
#endif
#endif /* BSP_CAN_H */
