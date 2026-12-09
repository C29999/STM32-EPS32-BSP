/*********************************************************************************************************************
 * 文件名称：bsp_thruster.h
 * 文件说明：5路推进器/电调的板级控制接口，使用微秒脉宽与逐路参数限制。
 *
 * 硬件资源：PE9/PE11/PE13/PE14（TIM1 CH1～4）、PE5（TIM9 CH1）；通道按原理图的接口编号排列。
 * 主要功能：确认设备参数后配置、启停、设置脉宽、读取运行/失联状态；限幅策略为越界拒绝。
 * 依赖关系：bsp_pwm 共用状态机、STM32 HAL 和 CubeMX tim.c；本封装不重复初始化定时器。
 * 初始化顺序：CubeMX TIM1/3/9 → bsp_board_init → configure → start → 定期 set_pulse_us。
 * 调用方式：编号使用 BSP_THRUSTER_1 等枚举；每轮 app_bringup_process 已维护共用超时管理。
 * 限制说明：所有接口仅主循环调用，禁止 ISR/并发；无延时，CCR 在下个周期更新。
 *   默认无设备配置、无脉冲。超时后 stop 再 start 才能恢复，不绑定 CAN 或电脑心跳。
 *   电调启动、解锁、中位、单向/双向及失联行为必须按真实型号确认；未实现转速闭环或电调校准。
 * 修改方式：频率与引脚通过 .ioc 生成；共享定时器的各路频率一致；设备参数通过 configure 明确传入。
 *   单位、超时范围、紧急停机及验证边界详见 bsp_pwm.h；设备有效配置不能由候选示例代替。
 *********************************************************************************************************************/
#ifndef BSP_THRUSTER_H
#define BSP_THRUSTER_H
#include "bsp_pwm.h"
#ifdef __cplusplus
extern "C" {
#endif
/* 枚举值从 0 开始，名称尾号对应实物接口，禁止传入超出 COUNT 的编号。 */
typedef enum {
    BSP_THRUSTER_1 = 0, BSP_THRUSTER_2, BSP_THRUSTER_3, BSP_THRUSTER_4, BSP_THRUSTER_5,
    BSP_THRUSTER_COUNT
} bsp_thruster_id_t;

/** @brief 保存该路设备配置；失败保留原配置。@param id 接口编号。@param config 非空且已确认。
 * @return bsp_pwm 状态码。@pre 板级初始化成功且该路停止；仅主循环，无阻塞。 */
bsp_pwm_status_t bsp_thruster_configure(bsp_thruster_id_t id, const bsp_pwm_config_t *config);
/** @brief 以 safe_pulse_us 开始输出并计时。@param id 已配置且停止的编号。
 * @return bsp_pwm 状态码。@pre 仅主循环；无阻塞，不保证设备已完成启动或解锁。 */
bsp_pwm_status_t bsp_thruster_start(bsp_thruster_id_t id);
/** @brief 设置微秒脉宽，合法命令刷新超时。@param id ACTIVE 通道。@param pulse_us 配置范围内脉宽。
 * @return bsp_pwm 状态码，越界/迟到不更新命令。@pre 仅主循环；无阻塞，下一更新事件生效。 */
bsp_pwm_status_t bsp_thruster_set_pulse_us(bsp_thruster_id_t id, uint32_t pulse_us);
/** @brief 停止脉冲并解除普通超时锁存。@param id 接口编号。
 * @return bsp_pwm 状态码。@pre 仅主循环，无阻塞，最长一个周期生效；机械响应尚需实测。 */
bsp_pwm_status_t bsp_thruster_stop(bsp_thruster_id_t id);
/** @brief 读取该路的软件状态。@param id 接口编号。@param snapshot 非空输出。
 * @return bsp_pwm 状态码。@pre 仅主循环，无阻塞；目标脉宽不是实测波形。 */
bsp_pwm_status_t bsp_thruster_get_snapshot(bsp_thruster_id_t id, bsp_pwm_snapshot_t *snapshot);
#ifdef __cplusplus
}
#endif
#endif /* BSP_THRUSTER_H */
