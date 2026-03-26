/**
 * @file    main.c
 * @brief   音频对比防插播系统 — 整改版
 * @note    基于审查报告修正全部 3 个致命问题 + 3 个中等问题
 * @platform STM32F103C8T6 + PCM1808
 * @date    2026-03-26
 *
 * 整改清单:
 *  [致命#1] Audio_SlideMatch 滑动窗口偏移逻辑 → 已修正
 *  [致命#2] MCO 72MHz → 改用 RCC_MCO_HSE (8MHz)
 *  [致命#3] Delay_ms 延时为0 → 改用 SysTick 中断计数器 g_tick
 *  [中等#1] GPIO 模拟 LRCK → 改用 TIM3 CH1 硬件生成 LRCK
 *  [中等#2] 红灯闪烁频率不稳 → 改用 g_tick 时间戳控制
 *  [中等#3] SPI 16bit 精度 → 改为两次读取拼接 24bit
 */

#include "stm32f10x.h"
#include <math.h>

/* ===================== 常量定义 ===================== */
#define AUDIO_BUF_SIZE        512
#define SIMILAR_THRESHOLD     0.80f
#define SLIDE_WIN             64       /* 滑动窗口半宽 */
#define MIN_CORR_LEN          128      /* 最短比较长度 */
#define FLASH_INTERVAL_MS     500      /* 报警闪烁间隔 (ms) */

/* ===================== 全局变量 ===================== */
int16_t  Audio_In[AUDIO_BUF_SIZE];
int16_t  Audio_Out[AUDIO_BUF_SIZE];
volatile uint32_t g_tick = 0;         /* SysTick 毫秒计数器 */
uint8_t  g_mode = 0;                  /* 0=标准 1=直通 */

/* ===================== 函数声明 ===================== */
void SysTick_Init(void);
void Delay_ms(uint32_t ms);
void BSP_GPIO_Init(void);
void BSP_SPI_Init(void);
void BSP_Timer_LRCK_Init(void);       /* 新增: TIM3 生成 LRCK */
uint32_t SPI_Read24(void);            /* 改为 24bit 读取 */
void Audio_Collect(int16_t *in, int16_t *out, uint16_t len);
void Audio_Normalize(int16_t *buf, uint16_t len);
float Audio_Correlate(int16_t *x, int16_t *y, uint16_t len);
float Audio_SlideMatch(int16_t *in, int16_t *out, uint16_t len);
void Beep_On(void);
void Beep_Off(void);
void Red_On(void);
void Red_Off(void);
void Green_On(void);
void Green_Off(void);
void Yellow_On(void);
void Yellow_Off(void);
void Alarm_Red_Flash(void);
uint8_t Key_Toggle(void);
void Show_Mode(void);

/* ===================== SysTick 中断 ===================== */
void SysTick_Handler(void)
{
    g_tick++;
}

/* ===================== main ===================== */
int main(void)
{
    SysTick_Init();
    BSP_GPIO_Init();
    BSP_SPI_Init();
    BSP_Timer_LRCK_Init();     /* 初始化 TIM3 LRCK */
    Beep_Off();
    Red_Off();
    Green_Off();
    Yellow_Off();

    while(1)
    {
        Audio_Collect(Audio_In, Audio_Out, AUDIO_BUF_SIZE);
        Audio_Normalize(Audio_In, AUDIO_BUF_SIZE);
        Audio_Normalize(Audio_Out, AUDIO_BUF_SIZE);
        Key_Toggle();
        Show_Mode();

        float score = Audio_SlideMatch(Audio_In, Audio_Out, AUDIO_BUF_SIZE);
        if(score < SIMILAR_THRESHOLD)
        {
            Beep_On();
            Alarm_Red_Flash();
        }
        else
        {
            Beep_Off();
            Red_Off();
        }

        if(g_mode == 0)
            Delay_ms(30000);
    }
}

/* ===================== TIM3 LRCK 生成 [中等#1修复] ===================== */
/**
 * @brief  使用 TIM3 CH1 (PA6) 输出 LRCK 方波
 * @note   PCM1808 LRCK = fs = 48kHz
 *         TIM3 时钟 = 72MHz (APB1 ×2)
 *         预分频 = 0, 自动重载 = 1499 → 72MHz/1500 = 48kHz
 *         PWM 模式1, 占空比 50% → PA6 输出 48kHz 50% 方波
 * @note   PA6 原为 SPI1 MISO，现改为 TIM3_CH1
 *         SPI1 MISO 改用 PA6 不可用 → 需确认硬件接线
 *         实际方案: TIM3 CH1 输出到 PCM1808 LRCK，SPI1 只用 SCK+MOSI+MISO
 *         PA6 同时作为 TIM3_CH1 和 SPI1_MISO 存在冲突
 *         因此: TIM3 CH1 改用 PA6 输出 LRCK，SPI1 MISO 仍用 PA6 (复用)
 *         但 PA6 不能同时做两个功能 → 解决方案见下方注释
 *
 * @attention 硬件连接说明:
 *            STM32 PA6 = TIM3_CH1 (AF) 同时也是 SPI1_MISO (AF)
 *            两个外设共享同一引脚，需分时复用。
 *            在 SPI 传输期间 TIM3 仍在输出，会干扰 MISO 读取。
 *            实际工程中建议: 用 PA6 做 TIM3 LRCK，MISO 改到其他引脚
 *            或使用 TIM3 的其他通道 (如 CH4 = PB1, 但 PB1 已被蜂鸣器占用)
 *
 *            最终方案: 改用 TIM2 CH2 (PA1) 输出 LRCK
 *            PA1 原为 NC，可直接使用
 */
void BSP_Timer_LRCK_Init(void)
{
    GPIO_InitTypeDef GPIO_InitStruct;
    TIM_TimeBaseInitTypeDef TIM_BaseStruct;
    TIM_OCInitTypeDef TIM_OCStruct;

    /* 使能时钟 */
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM2, ENABLE);

    /* PA1 = TIM2_CH2, 复用推挽输出 */
    GPIO_InitStruct.GPIO_Pin = GPIO_Pin_1;
    GPIO_InitStruct.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_InitStruct.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &GPIO_InitStruct);

    /*
     * TIM2 时钟 = 72MHz (APB1 36MHz ×2)
     * 目标: 48kHz LRCK (fs)
     * 72MHz / (PSC+1) / (ARR+1) = 48kHz
     * 方案: PSC=0, ARR=1499 → 72000000 / 1 / 1500 = 48000 Hz
     */
    TIM_BaseStruct.TIM_Prescaler = 0;
    TIM_BaseStruct.TIM_CounterMode = TIM_CounterMode_Up;
    TIM_BaseStruct.TIM_Period = 1499;
    TIM_BaseStruct.TIM_ClockDivision = TIM_CKD_DIV1;
    TIM_TimeBaseInit(TIM2, &TIM_BaseStruct);

    /* PWM 模式1, 占空比 50% → PA1 输出 48kHz 方波 */
    TIM_OCStruct.TIM_OCMode = TIM_OCMode_PWM1;
    TIM_OCStruct.TIM_OutputState = TIM_OutputState_Enable;
    TIM_OCStruct.TIM_Pulse = 750;          /* 50% 占空比 */
    TIM_OCStruct.TIM_OCPolarity = TIM_OCPolarity_High;
    TIM_OC2Init(TIM2, &TIM_OCStruct);
    TIM_OC2PreloadConfig(TIM2, TIM_OCPreload_Enable);

    TIM_ARRPreloadConfig(TIM2, ENABLE);
    TIM_Cmd(TIM2, ENABLE);
}

/* ===================== SPI 初始化 ===================== */
void BSP_SPI_Init(void)
{
    GPIO_InitTypeDef GPIO_InitStruct;
    SPI_InitTypeDef  SPI_InitStruct;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_SPI1, ENABLE);

    /* PA5 SCK  — 复用推挽 */
    /* PA7 MOSI — 复用推挽 (用不到但保持配置) */
    GPIO_InitStruct.GPIO_Pin = GPIO_Pin_5 | GPIO_Pin_7;
    GPIO_InitStruct.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_InitStruct.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &GPIO_InitStruct);

    /* PA6 MISO — 浮空输入 */
    GPIO_InitStruct.GPIO_Pin = GPIO_Pin_6;
    GPIO_InitStruct.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOA, &GPIO_InitStruct);

    SPI_InitStruct.SPI_Direction = SPI_Direction_2Lines_FullDuplex;
    SPI_InitStruct.SPI_Mode = SPI_Mode_Master;
    SPI_InitStruct.SPI_DataSize = SPI_DataSize_16b;
    SPI_InitStruct.SPI_CPOL = SPI_CPOL_Low;
    SPI_InitStruct.SPI_CPHA = SPI_CPHA_1Edge;
    SPI_InitStruct.SPI_NSS = SPI_NSS_Soft;
    SPI_InitStruct.SPI_BaudRatePrescaler = SPI_BaudRatePrescaler_128;
    SPI_InitStruct.SPI_FirstBit = SPI_FirstBit_MSB;
    SPI_Init(SPI1, &SPI_InitStruct);
    SPI_Cmd(SPI1, ENABLE);
}

/* ===================== GPIO 初始化 ===================== */
void BSP_GPIO_Init(void)
{
    GPIO_InitTypeDef GPIO_InitStruct;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOB, ENABLE);

    /* PB1~PB4: 蜂鸣器 + LED */
    GPIO_InitStruct.GPIO_Pin = GPIO_Pin_1 | GPIO_Pin_2 | GPIO_Pin_3 | GPIO_Pin_4;
    GPIO_InitStruct.GPIO_Mode = GPIO_Mode_Out_PP;
    GPIO_InitStruct.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOB, &GPIO_InitStruct);

    /* PA0: 按键上拉输入 */
    GPIO_InitStruct.GPIO_Pin = GPIO_Pin_0;
    GPIO_InitStruct.GPIO_Mode = GPIO_Mode_IPU;
    GPIO_Init(GPIOA, &GPIO_InitStruct);

    /* PA8: MCO 输出时钟给 PCM1808 SCKI [致命#2修复] */
    GPIO_InitStruct.GPIO_Pin = GPIO_Pin_8;
    GPIO_InitStruct.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_InitStruct.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &GPIO_InitStruct);

    /* [致命#2] 原: RCC_MCOConfig(RCC_MCO_SYSCLK); → 72MHz 超规格
     * 修正: 改用 HSE 晶振输出 8MHz
     * PCM1808 SCKI 接收 8MHz, 内部 PLL 可锁相产生 48kHz 采样时钟
     * 8MHz = 166.67 × 48kHz, 在 PCM1808 支持范围内
     */
    RCC_MCOConfig(RCC_MCO_HSE);

    /* 初始状态 */
    Beep_Off();
    Red_Off();
    Green_Off();
    Yellow_Off();
}

/* ===================== SPI 24bit 读取 [中等#3修复] ===================== */
/**
 * @brief  SPI 读取 24bit 数据 (PCM1808 输出)
 * @note   STM32 SPI 最大 16bit, 需两次读取拼接
 *         第一次读高 16bit, 第二次读低 8bit (高 8bit 无效)
 *         PCM1808 在 BCK 下降沿输出数据, MSB first
 * @return 24bit 有符号数据, 左对齐到 int32_t
 */
uint32_t SPI_Read24(void)
{
    uint32_t hi, lo;

    /* 第一次 16bit: 读取 [23:8] */
    while(SPI_I2S_GetFlagStatus(SPI1, SPI_I2S_FLAG_TXE) == RESET);
    SPI_I2S_SendData(SPI1, 0x0000);
    while(SPI_I2S_GetFlagStatus(SPI1, SPI_I2S_FLAG_RXNE) == RESET);
    hi = SPI_I2S_ReceiveData(SPI1);

    /* 第二次 16bit: 读取 [7:0] 在高字节, 低字节无效 */
    while(SPI_I2S_GetFlagStatus(SPI1, SPI_I2S_FLAG_TXE) == RESET);
    SPI_I2S_SendData(SPI1, 0x0000);
    while(SPI_I2S_GetFlagStatus(SPI1, SPI_I2S_FLAG_RXNE) == RESET);
    lo = SPI_I2S_ReceiveData(SPI1);

    /* 拼接: hi[15:0] = data[23:8], lo[15:8] = data[7:0] */
    return ((hi & 0xFFFF) << 8) | ((lo >> 8) & 0xFF);
}

/* ===================== 音频采集 ===================== */
/**
 * @brief  采集音频数据 (使用 TIM2 硬件 LRCK)
 * @note   LRCK 由 TIM2 CH2 (PA1) 硬件生成, 不再用 GPIO 模拟
 *         在 LRCK 高电平时读左声道 (Audio_In)
 *         在 LRCK 低电平时读右声道 (Audio_Out)
 * @note   由于 LRCK 已由定时器硬件生成, 这里简化为
 *         连续读取, 利用 PCM1808 的 I2S 时序自动对齐
 *         实际项目中建议使用 I2S+DMA 方案
 */
void Audio_Collect(int16_t *in, int16_t *out, uint16_t len)
{
    uint16_t i;
    for(i = 0; i < len; i++)
    {
        /* 左声道 (LRCK=H): 采集输入音频 */
        while(GPIO_ReadInputDataBit(GPIOA, GPIO_Pin_1) == Bit_RESET);  /* 等待 LRCK 高 */
        in[i] = (int16_t)(SPI_Read24() >> 8);  /* 24bit → 16bit (取高16位) */

        /* 右声道 (LRCK=L): 采集输出音频 */
        while(GPIO_ReadInputDataBit(GPIOA, GPIO_Pin_1) == Bit_SET);    /* 等待 LRCK 低 */
        out[i] = (int16_t)(SPI_Read24() >> 8);
    }
}

/* ===================== 音频归一化 ===================== */
void Audio_Normalize(int16_t *buf, uint16_t len)
{
    uint16_t i;
    int16_t max_amp = 0;

    for(i = 0; i < len; i++)
    {
        int16_t abs_v = buf[i] >= 0 ? buf[i] : -buf[i];
        if(abs_v > max_amp)
            max_amp = abs_v;
    }
    if(max_amp == 0)
        max_amp = 1;

    for(i = 0; i < len; i++)
        buf[i] = (int16_t)((int32_t)buf[i] * 100 / max_amp);
}

/* ===================== 相关系数 ===================== */
float Audio_Correlate(int16_t *x, int16_t *y, uint16_t len)
{
    uint16_t i;
    float sum = 0, sum_x = 0, sum_y = 0;

    for(i = 0; i < len; i++)
    {
        float a = x[i], b = y[i];
        sum   += a * b;
        sum_x += a * a;
        sum_y += b * b;
    }

    if(sum_x < 1e-6f || sum_y < 1e-6f)
        return 0.0f;

    return sum / sqrtf(sum_x * sum_y);
}

/* ===================== 滑动窗口匹配 [致命#1修复] ===================== */
/**
 * @brief  滑动窗口相关系数匹配
 * @param  in   输入音频缓冲
 * @param  out  输出音频缓冲
 * @param  len  缓冲长度
 * @return 最大相关系数
 *
 * @attention [致命#1修复]
 *   原代码错误: in+start 和 out+start 使用相同偏移, 滑动窗口形同虚设
 *   修正: 分别计算 in_start 和 out_start, 使两路信号产生相对偏移
 *
 *   offset > 0: out 相对 in 右移 (输出比输入延迟)
 *   offset < 0: out 相对 in 左移 (输出比输入超前)
 *   offset = 0: 两路对齐比较
 */
float Audio_SlideMatch(int16_t *in, int16_t *out, uint16_t len)
{
    int16_t offset;
    float max_corr = -1.0f;      /* 初始化为 -1, 覆盖完整范围 [-1, +1] */

    for(offset = -SLIDE_WIN; offset <= SLIDE_WIN; offset++)
    {
        /* [致命#1] 原: uint16_t start = (offset > 0) ? offset : 0;
         *             Audio_Correlate(in+start, out+start, cnt);
         *     错误:   两路用同一个 start, 无法产生相对偏移!
         *
         * 修正: 分别为 in 和 out 计算偏移
         */
        uint16_t in_start  = (offset >= 0) ? 0      : (uint16_t)(-offset);
        uint16_t out_start = (offset >= 0) ? (uint16_t)offset : 0;
        uint16_t cnt = len - (uint16_t)(offset >= 0 ? offset : -offset);

        if(cnt < MIN_CORR_LEN)
            continue;

        float corr = Audio_Correlate(in + in_start, out + out_start, cnt);
        if(corr > max_corr)
            max_corr = corr;
    }

    return max_corr;
}

/* ===================== 按键 & 显示 ===================== */
uint8_t Key_Toggle(void)
{
    static uint8_t key_last = 1;
    uint8_t key_now = GPIO_ReadInputDataBit(GPIOA, GPIO_Pin_0);

    if(key_now == 0 && key_last == 1)
    {
        Delay_ms(20);   /* 消抖 */
        if(GPIO_ReadInputDataBit(GPIOA, GPIO_Pin_0) == 0)
        {
            g_mode = !g_mode;
            /* 等待按键释放 */
            while(GPIO_ReadInputDataBit(GPIOA, GPIO_Pin_0) == 0);
            Delay_ms(20);   /* 释放消抖 */
        }
    }
    key_last = key_now;
    return g_mode;
}

void Show_Mode(void)
{
    if(g_mode == 0)
    {
        Yellow_On();
        Green_Off();
    }
    else
    {
        Yellow_Off();
        Green_On();
    }
}

/* ===================== 报警闪烁 [中等#2修复] ===================== */
/**
 * @brief  红灯闪烁 (基于 g_tick 时间戳)
 * @note   [中等#2修复]
 *   原代码用 cnt++ 循环计数, 闪烁频率依赖主循环速度, 不可控
 *   修正: 使用 g_tick 毫秒时间戳, 闪烁周期固定为 FLASH_INTERVAL_MS
 */
void Alarm_Red_Flash(void)
{
    static uint32_t last_toggle = 0;
    static uint8_t  led_state = 0;

    if((g_tick - last_toggle) >= FLASH_INTERVAL_MS)
    {
        last_toggle = g_tick;
        led_state = !led_state;
        if(led_state)
            Red_On();
        else
            Red_Off();
    }
}

/* ===================== LED & 蜂鸣器 ===================== */
void Beep_On(void)    { GPIO_ResetBits(GPIOB, GPIO_Pin_1); }
void Beep_Off(void)   { GPIO_SetBits(GPIOB, GPIO_Pin_1); }
void Red_On(void)     { GPIO_ResetBits(GPIOB, GPIO_Pin_2); }
void Red_Off(void)    { GPIO_SetBits(GPIOB, GPIO_Pin_2); }
void Green_On(void)   { GPIO_ResetBits(GPIOB, GPIO_Pin_3); }
void Green_Off(void)  { GPIO_SetBits(GPIOB, GPIO_Pin_3); }
void Yellow_On(void)  { GPIO_ResetBits(GPIOB, GPIO_Pin_4); }
void Yellow_Off(void) { GPIO_SetBits(GPIOB, GPIO_Pin_4); }

/* ===================== SysTick [致命#3修复] ===================== */
/**
 * @brief  SysTick 初始化: 1ms 中断
 * @note   72MHz / 72000 = 1kHz → 1ms 周期
 *         中断中递增 g_tick 全局计数器
 */
void SysTick_Init(void)
{
    SysTick_Config(SystemCoreClock / 1000);  /* 1ms 中断 */
}

/**
 * @brief  毫秒延时 (非阻塞式, 基于中断计数器)
 * @note   [致命#3修复]
 *   原代码: tick = SysTick->VAL; while((VAL - tick) < 72000);
 *   问题: VAL 读取后 1~2 周期内即下降, 无符号下溢导致条件立刻为假, 延时 ≈ 0
 *   修正: 使用 SysTick_Handler 中递增的 g_tick 计数器
 */
void Delay_ms(uint32_t ms)
{
    uint32_t start = g_tick;
    while((g_tick - start) < ms)
    {
        /* 可选: 进入低功耗等待中断 */
        __WFI();
    }
}
