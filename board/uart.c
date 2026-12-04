/**
  ******************************************************************************
  * @file    uart.c
  * @brief   USART1（ST-Link VCP）中断发送 + 环形缓冲 + 精简格式化输出
  *
  *          设计取舍：
  *            - 发送用中断 + 环形缓冲：Log_Printf() 只做格式化与入队，
  *              串口慢（115200 ≈ 11.5 KB/s）也不会阻塞调用者。
  *              环形缓冲满时丢弃新数据并计数，绝不等待。
  *            - 自己写格式化而不用 newlib 的 vsnprintf：后者在有浮点格式时会拉进
  *              几十 KB 的库代码，且内部可能加锁；我们只需要整数与字符串。
  *            - 初始化在 PRE_KERNEL_1 级（见文件末尾的 SYS_INIT），
  *              所以 OSInit() 之前就能打印。
  ******************************************************************************
  */

#include <stdarg.h>
#include <string.h>

#include "stm32f4xx_hal.h"

#include "board/uart.h"
#include "core/init.h"

/* ---------------------------------------------------------------- 硬件 */

static UART_HandleTypeDef s_huart1;

/* 环形缓冲：head 由生产者（任务/中断上下文）推进，tail 由发送中断推进。
 * 单生产者单消费者，8 位索引自然回绕，不需要加锁。 */
static volatile uint8_t  s_tx_ring[UART_TX_RING_SIZE];
static volatile uint32_t s_tx_head;
static volatile uint32_t s_tx_tail;
static volatile uint32_t s_tx_dropped;

/* 接收：中断里进一个小 FIFO，UART_ReadByte() 取走。
 * 只用于短命令（例如 'D' 触发日志导出）。做成 FIFO 是因为命令可能
 * 在日志导出的几十秒里到达，单槽会被后一个字节覆盖掉。 */
#define UART_RX_FIFO_SIZE 8u
static volatile uint8_t  s_rx_fifo[UART_RX_FIFO_SIZE];
static volatile uint8_t  s_rx_head;
static volatile uint8_t  s_rx_tail;
static volatile uint32_t s_rx_dropped;

/* ---------------------------------------------------------------- 内部函数 */

/**
  * @brief 启动发送：队列非空就打开 TXE 中断，由中断把队列排空
  * @note  早先用 HAL_UART_Transmit_IT() 一次一字节接力，出过"卡在等 TC"的故障：
  *        s_tx_busy 保持 1、TXEIE 已清、TCIE 还开着却迟迟不进中断，于是环形缓冲
  *        被填满、所有帧被丢弃，而且表现为**偶发**。这类状态机不值得继续调试，
  *        改成在 TXE 中断里直接写 DR、队列空就关中断（见 USART1_IRQHandler）。
  */
static inline void uart_kick_tx(void)
{
    if (s_tx_head != s_tx_tail) {
        USART1->CR1 |= USART_CR1_TXEIE;
    }
}

/** @brief 把无符号整数按进制写进临时缓冲，返回长度 */
/**
  * @brief 把无符号整数按 base 写成字符串，左补 pad 到 width
  * @return 写入的字符数（不含结尾 NUL）
  * @note  宽度上限 16：再大会写出调用者的缓冲区。
  */
static int fmt_unsigned(char *out, uint32_t value, uint32_t base, int width, char pad)
{
    char tmp[16];
    int n = 0;
    int total;
    int i;

    do {
        uint32_t digit = value % base;
        tmp[n++] = (digit < 10u) ? (char)('0' + digit) : (char)('a' + (digit - 10u));
        value /= base;
    } while ((value != 0u) && (n < (int)sizeof(tmp)));

    if (width > 16) {
        width = 16;
    }
    total = (width > n) ? width : n;

    for (i = 0; i < total - n; i++) {
        out[i] = pad;
    }
    for (i = n - 1; i >= 0; i--) {
        out[total - n + (n - 1 - i)] = tmp[i];
    }
    return total;
}

static int fmt_signed(char *out, int32_t value, int width, char pad)
{
    if (value < 0) {
        out[0] = '-';
        return 1 + fmt_unsigned(out + 1, (uint32_t)(-(int64_t)value), 10u, width > 0 ? width - 1 : 0, pad);
    }
    return fmt_unsigned(out, (uint32_t)value, 10u, width, pad);
}

/* ---------------------------------------------------------------- 对外接口 */

int UART_PutByte(uint8_t byte)
{
    uint32_t next = (s_tx_head + 1u) % UART_TX_RING_SIZE;

    if (next == s_tx_tail) {
        s_tx_dropped++;                     /* 满：丢弃，绝不阻塞 */
        return -1;
    }
    s_tx_ring[s_tx_head] = byte;
    s_tx_head = next;

    uart_kick_tx();                         /* 内部会判断是否已有发送在进行 */
    return 0;
}

size_t UART_Write(const uint8_t *data, size_t len)
{
    size_t sent = 0u;

    if (data == NULL) {
        return 0u;
    }
    while (sent < len) {
        if (UART_PutByte(data[sent]) != 0) {
            break;
        }
        sent++;
    }
    return sent;
}

int UART_ReadByte(uint8_t *out)
{
    if ((out == NULL) || (s_rx_head == s_rx_tail)) {
        return 0;
    }
    *out = s_rx_fifo[s_rx_tail];
    s_rx_tail = (uint8_t)((s_rx_tail + 1u) % UART_RX_FIFO_SIZE);
    return 1;
}

uint32_t UART_TxFree(void)
{
    /* 环形缓冲永远空一格才能区分空/满（与 UART_PutByte 的判满一致） */
    return (UART_TX_RING_SIZE - 1u) - UART_TxPending();
}

uint32_t UART_TxPending(void)
{
    return (s_tx_head + UART_TX_RING_SIZE - s_tx_tail) % UART_TX_RING_SIZE;
}

int Log_Printf(const char *fmt, ...)
{
    char line[128];
    int n = 0;
    va_list ap;

    if (fmt == NULL) {
        return 0;
    }

    va_start(ap, fmt);
    while (*fmt != '\0' && n < (int)sizeof(line) - 1) {
        if (*fmt != '%') {
            line[n++] = *fmt++;
            continue;
        }

        fmt++;
        char pad = ' ';
        int width = 0;
        int lng = 0;

        if (*fmt == '0') {
            pad = '0';
            fmt++;
        }
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (*fmt - '0');
            fmt++;
        }
        while (*fmt == 'l') {
            lng++;
            fmt++;
        }

        switch (*fmt) {
        case 'd':
        case 'i':
            if (lng > 0) {
                n += fmt_signed(&line[n], (int32_t)va_arg(ap, long), width, pad);
            } else {
                n += fmt_signed(&line[n], va_arg(ap, int), width, pad);
            }
            break;
        case 'u':
            n += fmt_unsigned(&line[n],
                              (lng > 0) ? (uint32_t)va_arg(ap, unsigned long)
                                        : va_arg(ap, unsigned int), 10u, width, pad);
            break;
        case 'x':
            n += fmt_unsigned(&line[n],
                              (lng > 0) ? (uint32_t)va_arg(ap, unsigned long)
                                        : va_arg(ap, unsigned int), 16u, width, pad);
            break;
        case 's': {
            const char *str = va_arg(ap, const char *);
            if (str == NULL) {
                str = "(null)";
            }
            while (*str != '\0' && n < (int)sizeof(line) - 1) {
                line[n++] = *str++;
            }
            break;
        }
        case 'c':
            line[n++] = (char)va_arg(ap, int);
            break;
        case '%':
            line[n++] = '%';
            break;
        default:
            line[n++] = '%';
            if (*fmt != '\0' && n < (int)sizeof(line) - 1) {
                line[n++] = *fmt;
            }
            break;
        }
        if (*fmt != '\0') {
            fmt++;
        }
    }
    va_end(ap);

    line[n] = '\0';
    return (int)UART_Write((const uint8_t *)line, (size_t)n);
}

/* ---------------------------------------------------------------- 硬件初始化 */

int UART_Init(void)
{
    GPIO_InitTypeDef gpio = {0};

    __HAL_RCC_USART1_CLK_ENABLE();
    __HAL_RCC_GPIOA_CLK_ENABLE();

    /* PA9 = USART1_TX（复用推挽），PA10 = USART1_RX（复用输入） */
    gpio.Pin       = GPIO_PIN_9 | GPIO_PIN_10;
    gpio.Mode      = GPIO_MODE_AF_PP;
    gpio.Pull      = GPIO_PULLUP;
    gpio.Speed     = GPIO_SPEED_FREQ_VERY_HIGH;
    gpio.Alternate = GPIO_AF7_USART1;
    HAL_GPIO_Init(GPIOA, &gpio);

    s_huart1.Instance          = USART1;
    s_huart1.Init.BaudRate     = 115200u;
    s_huart1.Init.WordLength   = UART_WORDLENGTH_8B;
    s_huart1.Init.StopBits     = UART_STOPBITS_1;
    s_huart1.Init.Parity       = UART_PARITY_NONE;
    s_huart1.Init.Mode         = UART_MODE_TX_RX;
    s_huart1.Init.HwFlowCtl    = UART_HWCONTROL_NONE;
    s_huart1.Init.OverSampling = UART_OVERSAMPLING_16;
    if (HAL_UART_Init(&s_huart1) != HAL_OK) {
        return -1;
    }

    /* 接收中断也要开：PC 靠发单字节命令触发日志导出 */
    __HAL_UART_ENABLE_IT(&s_huart1, UART_IT_RXNE);

    /* 优先级设为最低，串口中断不能打断节拍与调度相关的中断 */
    HAL_NVIC_SetPriority(USART1_IRQn, 15u, 0u);
    HAL_NVIC_EnableIRQ(USART1_IRQn);
    return 0;
}

/**
  * @brief USART1 中断：直接把环形缓冲里的字节往 DR 里送
  * @note  不走 HAL 的逐字节状态机，避免"等 TC"卡死。队列空就关 TXEIE，
  *        下次入队时由 uart_kick_tx() 再打开。
  */
void USART1_IRQHandler(void)
{
    const uint32_t sr = USART1->SR;

    /* 接收：读 DR 清 RXNE，字节留给 UART_ReadByte() 取 */
    if ((sr & USART_SR_RXNE) != 0u) {
        const uint8_t byte = (uint8_t)(USART1->DR & 0xFFu);
        const uint8_t next = (uint8_t)((s_rx_head + 1u) % UART_RX_FIFO_SIZE);

        if (next != s_rx_tail) {
            s_rx_fifo[s_rx_head] = byte;
            s_rx_head = next;
        } else {
            s_rx_dropped++;
        }
    }

    /* 错误标志：读 SR 再读 DR 清零，避免反复进中断 */
    if ((sr & (USART_SR_ORE | USART_SR_FE | USART_SR_NE | USART_SR_PE)) != 0u) {
        (void)USART1->DR;
        (void)USART1->SR;
    }

    if (((USART1->CR1 & USART_CR1_TXEIE) != 0u) && ((sr & USART_SR_TXE) != 0u)) {
        if (s_tx_tail != s_tx_head) {
            USART1->DR = s_tx_ring[s_tx_tail];
            s_tx_tail = (s_tx_tail + 1u) % UART_TX_RING_SIZE;
        }
        if (s_tx_tail == s_tx_head) {
            USART1->CR1 &= ~USART_CR1_TXEIE;
        }
    }
}

/* 与设备/板级其它步骤一样用 SYS_INIT 注册：
 * 串口要尽早可用（PRE_KERNEL_1 级，优先级 15：时钟 0、节拍 10 之后）。 */
SYS_INIT(UART_Init, PRE_KERNEL_1, 15);
