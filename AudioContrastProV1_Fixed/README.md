# AudioContrastProV1 整整改版 — 项目说明

## 整改概要

本项目基于 `AudioContrastProV1` 原始代码，依据三轮独立审查（MiMo / Claude 交叉验证）发现的问题进行整改。

### 修复清单

| 级别 | 编号 | 问题 | 修复方式 |
|------|------|------|----------|
| 🔴 致命 | #1 | 滑动窗口两路偏移相同 | 分别计算 `in_start` / `out_start` |
| 🔴 致命 | #2 | MCO 72MHz 超 PCM1808 规格 | 改用 `RCC_MCO_HSE` (8MHz) |
| 🔴 致命 | #3 | Delay_ms 延时实际为 0 | 改用 `g_tick` 中断计数器 |
| 🟡 中等 | #1 | GPIO 模拟 LRCK 时序不稳定 | 改用 TIM2 CH2 硬件 PWM 输出 48kHz |
| 🟡 中等 | #2 | 红灯闪烁频率不可控 | 改用 `g_tick` 时间戳控制 |
| 🟡 中等 | #3 | SPI 16bit 丢失 8bit 精度 | 改为两次 16bit 读取拼接 24bit |

### 文件结构

```
AudioContrastProV1_Fixed/
├── Src/
│   ├── main.c               ← 整改后主程序
│   └── stm32f10x_it.c       ← 中断服务程序 (SysTick_Handler)
├── Doc/
│   ├── 硬件文档.md           ← 元器件清单 / 引脚分配 / 连接图
│   └── DEBUG调试流程.md      ← 分步调试指南
└── README.md                 ← 本文件
```

### 快速开始

1. 将 `Src/main.c` 和 `Src/stm32f10x_it.c` 复制到你的 Keil/IAR 工程
2. 确认删除或注释掉标准模板中的空 `SysTick_Handler`
3. 参照 `Doc/硬件文档.md` 完成硬件接线
4. 编译烧录
5. 参照 `Doc/DEBUG调试流程.md` 逐步验证

### 与原版的主要差异

| 对比项 | 原版 | 整改版 |
|--------|------|--------|
| LRCK 生成 | PA4 GPIO 手动翻转 | PA1 TIM2 CH2 硬件 PWM |
| MCO 时钟 | PA8 输出 72MHz | PA8 输出 8MHz |
| 延时函数 | SysTick->VAL 轮询 | g_tick 中断计数器 |
| 报警闪烁 | cnt++ 循环计数 | g_tick 时间戳 |
| SPI 数据宽度 | 16bit | 两次 16bit 拼接 24bit |
| 按键消抖 | 仅按下消抖 | 按下+释放双向消抖 |
| 滑动窗口 | in/out 同偏移 (失效) | in/out 分别偏移 (正确) |

### 引脚变更

| 信号 | 原版引脚 | 整改版引脚 | 变更原因 |
|------|----------|------------|----------|
| LRCK | PA4 (GPIO) | PA1 (TIM2_CH2) | 硬件定时器生成, 时序精确 |
| MCO | PA8 (72MHz) | PA8 (8MHz) | 符合 PCM1808 规格 |
| WS/LRCK 老接线 | PA4 | 不再使用 | 被 TIM2 替代 |

> **注意**: 原版 PA4 的接线需要移除, 改为 PA1 → PCM1808 LRCK。
