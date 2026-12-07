/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    can.c
  * @brief   This file provides code for the configuration
  *          of the CAN instances.
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "can.h"

/* USER CODE BEGIN 0 */
#include "bsp_can_irq.h"
/* 本文件由 CubeMX 维护：MX_CAN1_Init 配置 CAN1，bsp_can_init 负责过滤器和启动。
 * PD0/PD1 为 AF9；500kbit/s；收发与错误中断同优先级，回调不互相抢占。
 */
/* USER CODE END 0 */

CAN_HandleTypeDef hcan1;

/* CAN1 init function */
void MX_CAN1_Init(void)
{

  /* USER CODE BEGIN CAN1_Init 0 */
  /* 无参数/返回值；仅初始化控制器，CAN启动和过滤器配置由bsp_can_init执行。 */
  /* USER CODE END CAN1_Init 0 */

  /* USER CODE BEGIN CAN1_Init 1 */

  /* USER CODE END CAN1_Init 1 */
  hcan1.Instance = CAN1;
  hcan1.Init.Prescaler = 2;
  hcan1.Init.Mode = CAN_MODE_NORMAL;
  hcan1.Init.SyncJumpWidth = CAN_SJW_1TQ;
  hcan1.Init.TimeSeg1 = CAN_BS1_13TQ;
  hcan1.Init.TimeSeg2 = CAN_BS2_2TQ;
  hcan1.Init.TimeTriggeredMode = DISABLE;
  hcan1.Init.AutoBusOff = ENABLE;
  hcan1.Init.AutoWakeUp = DISABLE;
  hcan1.Init.AutoRetransmission = DISABLE;
  hcan1.Init.ReceiveFifoLocked = ENABLE;
  hcan1.Init.TransmitFifoPriority = ENABLE;
  if (HAL_CAN_Init(&hcan1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN CAN1_Init 2 */

  /* USER CODE END CAN1_Init 2 */

}

void HAL_CAN_MspInit(CAN_HandleTypeDef* canHandle)
{

  GPIO_InitTypeDef GPIO_InitStruct = {0};
  if(canHandle->Instance==CAN1)
  {
  /* USER CODE BEGIN CAN1_MspInit 0 */
  /* canHandle来自HAL；使能时钟、配置AF9引脚和同优先级中断，无返回值。 */
  /* USER CODE END CAN1_MspInit 0 */
    /* CAN1 clock enable */
    __HAL_RCC_CAN1_CLK_ENABLE();

    __HAL_RCC_GPIOD_CLK_ENABLE();
    /**CAN1 GPIO Configuration
    PD0     ------> CAN1_RX
    PD1     ------> CAN1_TX
    */
    GPIO_InitStruct.Pin = CAN_RX_Pin|CAN_TX_Pin;
    GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
    GPIO_InitStruct.Pull = GPIO_NOPULL;
    GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    GPIO_InitStruct.Alternate = GPIO_AF9_CAN1;
    HAL_GPIO_Init(GPIOD, &GPIO_InitStruct);

    /* CAN1 interrupt Init */
    HAL_NVIC_SetPriority(CAN1_TX_IRQn, 6, 0);
    HAL_NVIC_EnableIRQ(CAN1_TX_IRQn);
    HAL_NVIC_SetPriority(CAN1_RX0_IRQn, 6, 0);
    HAL_NVIC_EnableIRQ(CAN1_RX0_IRQn);
    HAL_NVIC_SetPriority(CAN1_SCE_IRQn, 6, 0);
    HAL_NVIC_EnableIRQ(CAN1_SCE_IRQn);
  /* USER CODE BEGIN CAN1_MspInit 1 */

  /* USER CODE END CAN1_MspInit 1 */
  }
}

void HAL_CAN_MspDeInit(CAN_HandleTypeDef* canHandle)
{

  if(canHandle->Instance==CAN1)
  {
  /* USER CODE BEGIN CAN1_MspDeInit 0 */
  /* 释放CAN1底层资源；BSP运行中不允许直接调用，当前恢复策略为硬件ABOM或复位。 */
  /* USER CODE END CAN1_MspDeInit 0 */
    /* Peripheral clock disable */
    __HAL_RCC_CAN1_CLK_DISABLE();

    /**CAN1 GPIO Configuration
    PD0     ------> CAN1_RX
    PD1     ------> CAN1_TX
    */
    HAL_GPIO_DeInit(GPIOD, CAN_RX_Pin|CAN_TX_Pin);

    /* CAN1 interrupt Deinit */
    HAL_NVIC_DisableIRQ(CAN1_TX_IRQn);
    HAL_NVIC_DisableIRQ(CAN1_RX0_IRQn);
    HAL_NVIC_DisableIRQ(CAN1_SCE_IRQn);
  /* USER CODE BEGIN CAN1_MspDeInit 1 */

  /* USER CODE END CAN1_MspDeInit 1 */
  }
}

/* USER CODE BEGIN 1 */
/* FIFO0消息通知：只搬运接收数据，应用层在主循环解析。 */
void HAL_CAN_RxFifo0MsgPendingCallback(CAN_HandleTypeDef *hcan) { bsp_can_on_rx_pending(hcan); }
/* 邮箱0发送完成：记录实际TXOK，不等同于对端应用确认。 */
void HAL_CAN_TxMailbox0CompleteCallback(CAN_HandleTypeDef *hcan) { bsp_can_on_tx_complete(hcan); }
/* 邮箱1发送完成：转入统一统计。 */
void HAL_CAN_TxMailbox1CompleteCallback(CAN_HandleTypeDef *hcan) { bsp_can_on_tx_complete(hcan); }
/* 邮箱2发送完成：转入统一统计。 */
void HAL_CAN_TxMailbox2CompleteCallback(CAN_HandleTypeDef *hcan) { bsp_can_on_tx_complete(hcan); }
/* 邮箱0取消完成：记录取消次数。 */
void HAL_CAN_TxMailbox0AbortCallback(CAN_HandleTypeDef *hcan) { bsp_can_on_tx_abort(hcan); }
/* 邮箱1取消完成：记录取消次数。 */
void HAL_CAN_TxMailbox1AbortCallback(CAN_HandleTypeDef *hcan) { bsp_can_on_tx_abort(hcan); }
/* 邮箱2取消完成：记录取消次数。 */
void HAL_CAN_TxMailbox2AbortCallback(CAN_HandleTypeDef *hcan) { bsp_can_on_tx_abort(hcan); }
/* CAN错误通知：累计错误位与溢出事件，消费HAL粘滞软件错误码。 */
void HAL_CAN_ErrorCallback(CAN_HandleTypeDef *hcan) { bsp_can_on_error(hcan); }
/* USER CODE END 1 */
