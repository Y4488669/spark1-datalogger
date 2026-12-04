/**
  ******************************************************************************
  * @file    uart.h
  * @brief   板载串口：USART1（ST-Link 虚拟串口，PA9=TX / PA10=RX，115200 8N1）
  *
  *          发送走中断 + 环形缓冲，printf 只往环形缓冲里塞字节就返回，不忙等。
  *          这是 Zephyr 侧踩过的坑：MINIMAL 日志模式下 printk 持锁 + 忙等，
  *          一行 180 字符要 15 ms，直接把 200 Hz 采样拖出缺口。
  ******************************************************************************
  */

#ifndef BOARD_UART_H_
#define BOARD_UART_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** 发送环形缓冲大小（2 的幂） */
#define UART_TX_RING_SIZE   2048u

/**
  * @brief 初始化 USART1（由 SYS_INIT 在 PRE_KERNEL_1 级调用）
  * @note  时钟与引脚都在这里配；不依赖 uC/OS-II
  */
int UART_Init(void);

/** @brief 写一个字节到环形缓冲；满时丢弃并返回 -1（不阻塞） */
int UART_PutByte(uint8_t byte);

/** @brief 写一段数据到环形缓冲；返回实际入队的字节数 */
size_t UART_Write(const uint8_t *data, size_t len);

/**
  * @brief 发送环形缓冲还有多少空闲字节
  * @note  多字节报文（例如采集卡的整帧）要先用它判空间：
  *        否则可能出现"头写进去了、载荷写不下"，总线上留下半截帧，
  *        接收端会当成 CRC 错误——这一帧其实还没开始就该被丢掉。
  */
uint32_t UART_TxFree(void);

/**
  * @brief 非阻塞读一个字节
  * @return 1 = 读到了（写到 *out）；0 = 没有数据
  * @note  串口只用来收单字节命令（例如 'D' 触发日志导出），
  *        所以不做环形缓冲，直接取 RXNE。
  */
int UART_ReadByte(uint8_t *out);

/**
  * @brief 格式化输出（不调用 printf，避免 malloc 与阻塞）
  * @return 入队的字节数；发生截断时返回实际写入量
  * @note  支持 %d %u %x %s %c %ld %lu %lx %% 与宽度/零填充（如 %08lx）
  */
int Log_Printf(const char *fmt, ...);

/** @brief 环形缓冲里还有多少字节没发出去（诊断用） */
uint32_t UART_TxPending(void);

#ifdef __cplusplus
}
#endif

#endif /* BOARD_UART_H_ */
