/*********************************************************************************************************************
 * 文件名称：app_can_test.h
 * 文件说明：板卡与电脑 USB-CAN 的临时 bring-up 协议，不属于通用 BSP 或最终产品协议。
 * 依赖关系：bsp_can、bsp_board 的毫秒时基；由 app_bringup_init/process 调用。
 * 使用方法：电脑设经典 CAN、500kbit/s、正常模式；发送标准数据帧0x701，板卡以0x702回显同DLC/数据。
 *           板卡每1000ms发0x700标准数据帧：版本1、标志、序号LE16、启动毫秒LE32。
 *           标志bit0=CAN已启动，bit1=当前bus-off，bit2=曾软件丢帧，其他位0。
 * 注意事项：不回应扩展帧、远程帧和其他ID；邮箱满直接计数拒绝，电脑可超时重试。
 *           每轮最多处理16帧，计数和tick允许回绕；提交成功不代表对方应用已收到。
 * 修改说明：下面集中管理ID/周期；接入正式协议前停用本测试，避免公共CAN总线上ID冲突。
 *********************************************************************************************************************/
#ifndef APP_CAN_TEST_H
#define APP_CAN_TEST_H
#include "bsp_can.h"
#ifdef __cplusplus
extern "C" {
#endif
#define APP_CAN_TEST_ENABLED 1U             /* 正式业务接入时可置0，BSP仍然可用。 */
#define APP_CAN_STATUS_ID 0x700U            /* 板卡主动状态帧，标准ID。 */
#define APP_CAN_REQUEST_ID 0x701U           /* 电脑请求帧，标准数据帧。 */
#define APP_CAN_REPLY_ID 0x702U             /* 板卡回显帧，标准数据帧。 */
#define APP_CAN_STATUS_INTERVAL_MS 1000U    /* 状态帧周期，不补发错过的周期。 */
#define APP_CAN_RX_BUDGET 16U               /* 每轮最多消费的接收帧数。 */

typedef struct {
    uint32_t rx_processed;                 /* 已从BSP队列取出的帧数。 */
    uint32_t rx_ignored;                   /* 非测试请求的帧数。 */
    uint32_t echo_submitted;               /* 回显成功提交到邮箱的次数。 */
    uint32_t echo_rejected;                /* 回显提交失败的次数。 */
    uint32_t status_submitted;             /* 周期状态帧提交成功次数。 */
    uint32_t status_rejected;              /* 周期状态帧提交失败次数。 */
    bsp_can_status_t last_send_status;     /* 最近一次提交结果。 */
} app_can_test_stats_t;

extern volatile app_can_test_stats_t g_app_can_test; /* 主循环更新的联调观察值。 */
extern volatile bsp_can_stats_t g_can_stats;        /* 每轮获取的BSP快照，非实时寄存器。 */
/** @brief 清测试统计、序号并建立周期起点；不清BSP队列和硬件统计。无参数/返回值。 */
void app_can_test_init(void);
/** @brief 主循环执行有限数量回显和周期状态提交；无等待、无参数/返回值。 */
void app_can_test_process(void);
#ifdef __cplusplus
}
#endif
#endif /* APP_CAN_TEST_H */
