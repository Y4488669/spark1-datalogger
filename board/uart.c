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
/* 单字节发送的落地缓冲：HAL_UART_Transmit_IT() 只保存指针，中断里才去读，
 * 所以不能用栈上的局部变量——那样中断读到的是栈垃圾（表现为串口全是乱码）。 */
static uint8_t           s_tx_byte;
static volatile uint8_t  s_tx_busy;     /* 1 = 有一字节正在中断发送中 */
static volatile uint32_t s_tx_head;
static volatile uint32_t s_tx_tail;
static volatile uint32_t s_tx_dropped;

/* ---------------------------------------------------------------- 内部函数 */

/**
  * @brief 启动下一字节的中断发送
  * @note  只有"当前没有发送在进行"时才取字节并启动，否则 HAL 会回 HAL_BUSY，
  *        而那时我们已经把字节从环形缓冲里取走了——那一个字节就丢了。
  *        所以 s_tx_busy 必须先判断再取数据，发送完成回调里清标志并再启动。
  */
static void uart_kick_tx(void)
{
    if (s_tx_busy != 0u) {
        return;
    }
    if (s_tx_head == s_tx_tail) {
        return;                             /* 没有待发数据 */
    }

    s_tx_byte = s_tx_ring[s_tx_tail];
    if (HAL_UART_Transmit_IT(&s_huart1, &s_tx_byte, 1u) == HAL_OK) {
        s_tx_busy = 1u;
        s_tx_tail = (s_tx_tail + 1u) % UART_TX_RING_SIZE;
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

    /* 优先级设为最低，串口中断不能打断节拍与调度相关的中断 */
    HAL_NVIC_SetPriority(USART1_IRQn, 15u, 0u);
    HAL_NVIC_EnableIRQ(USART1_IRQn);
    return 0;
}

/** @brief USART1 中断：发送完成就继续发下一个字节 */
void USART1_IRQHandler(void)
{
    HAL_UART_IRQHandler(&s_huart1);
}

/** @brief HAL 发送完成回调：从环形缓冲取下一个字节 */
void HAL_UART_TxCpltCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance != USART1) {
        return;
    }
    s_tx_busy = 0u;
    uart_kick_tx();
}

/** @brief 出错时重新启动发送，避免环形缓冲被永久堵住 */
void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance == USART1) {
        s_tx_busy = 0u;                     /* 出错后重新排队，避免环形缓冲被永久堵住 */
        uart_kick_tx();
    }
}

/* 与设备/板级其它步骤一样用 SYS_INIT 注册：
 * 串口要尽早可用（PRE_KERNEL_1 级，优先级 15：时钟 0、节拍 10 之后）。 */
SYS_INIT(UART_Init, PRE_KERNEL_1, 15);
