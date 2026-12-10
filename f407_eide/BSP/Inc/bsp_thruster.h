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

/**
 * @brief 保存该路推进器的已确认参数，并保持零脉宽。
 * @param id BSP_THRUSTER_1..BSP_THRUSTER_5；枚举值为 0..4，不直接传实物尾号 1..5。
 * @param config 非空完整配置；成功时复制内容，返回后调用方可复用。
 * @pre 板级 PWM 初始化成功；该路为 UNCONFIGURED 或 STOPPED；仅主循环调用。
 * @return bsp_pwm_configure 的状态码；非法 id 返回 BSP_PWM_BAD_ARGUMENT。
 * @note 成功清零该路命令/超时统计，失败保留原配置；仍须 start 才产生非零脉宽。
 */
bsp_pwm_status_t bsp_thruster_configure(bsp_thruster_id_t id, const bsp_pwm_config_t *config);
/**
 * @brief 提交 safe_pulse_us 启动值并开始命令超时计时。
 * @param id 已配置且处于 STOPPED 的推进器枚举。
 * @pre 仅主循环调用；应用已满足实际设备的供电和启动条件。
 * @return bsp_pwm_start 的状态码；未配置、运行中或超时锁存时不能直接启动。
 * @note 无等待；不执行电调校准或解锁序列。普通超时须先 stop 再 start。
 */
bsp_pwm_status_t bsp_thruster_start(bsp_thruster_id_t id);
/**
 * @brief 提交微秒脉宽；合法且未迟到的命令刷新该路期限。
 * @param id 处于 ACTIVE 的推进器枚举。
 * @param pulse_us 配置范围内的微秒数，包含 min/max 端点；不是转速、推力或占空比百分比。
 * @pre 仅主循环调用；恒定目标也须按期限持续提交。
 * @return bsp_pwm_set_pulse_us 的状态码；越界返回 OUT_OF_RANGE，首次发现到期返回 TIMED_OUT。
 * @note 到期检查先于脉宽检查，迟到调用会执行失联输出并锁存；恢复通信不会自动恢复 ACTIVE。
 *       正常命令在下一定时器更新事件生效，不重置其他共享通道的计数相位。
 */
bsp_pwm_status_t bsp_thruster_set_pulse_us(bsp_thruster_id_t id, uint32_t pulse_us);
/**
 * @brief 提交零脉宽，解除普通 FAILSAFE 锁存并进入 STOPPED。
 * @param id 推进器接口枚举；未配置的通道仍保持 UNCONFIGURED。
 * @pre 仅主循环调用；无等待，不改变其他通道。
 * @return bsp_pwm_stop 的状态码；紧急故障锁存时返回 FAULT，不能通过 stop 解锁。
 * @note 最长一个 PWM 周期后生效；不控制设备电源，也不保证电机已经停止。
 */
bsp_pwm_status_t bsp_thruster_stop(bsp_thruster_id_t id);
/**
 * @brief 读取该路提交脉宽、软件状态及累计统计。
 * @param id 推进器接口枚举。
 * @param snapshot 非空输出；参数合法时即使返回 NOT_READY 或 FAULT 也会写入诊断快照。
 * @pre 仅主循环调用，无等待；不推进超时判断或解除任何锁存。
 * @return bsp_pwm_get_snapshot 的状态码；BAD_ARGUMENT 时不改写输出。
 * @note pulse_us 是已提交的目标值，不是实测波形或转速反馈。
 */
bsp_pwm_status_t bsp_thruster_get_snapshot(bsp_thruster_id_t id, bsp_pwm_snapshot_t *snapshot);
#ifdef __cplusplus
}
#endif
#endif /* BSP_THRUSTER_H */
