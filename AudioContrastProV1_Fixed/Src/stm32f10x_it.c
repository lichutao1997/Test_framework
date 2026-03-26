/**
 * @file    stm32f10x_it.c
 * @brief   中断服务程序
 */

#include "stm32f10x.h"

/* 来自 main.c 的全局计数器 */
extern volatile uint32_t g_tick;

/**
 * @brief  SysTick 中断: 每 1ms 触发一次, 递增 g_tick
 */
void SysTick_Handler(void)
{
    g_tick++;
}

/* 其他中断按需添加 */
void NMI_Handler(void) {}
void HardFault_Handler(void) { while(1); }
void MemManage_Handler(void) { while(1); }
void BusFault_Handler(void)  { while(1); }
void UsageFault_Handler(void){ while(1); }
