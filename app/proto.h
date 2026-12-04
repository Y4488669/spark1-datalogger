/**
  ******************************************************************************
  * @file    proto.h
  * @brief   采集卡帧协议（USART1 → PC）
  *
  *          帧格式（小端）：
  *            A5 5A | type | len_lo len_hi | payload[len] | crc32(4)
  *          crc32 覆盖 type + len + payload，多项式与配置存储相同（IEEE 802.3）。
  *
  *          广播（不收上位机命令）：这条链路只做"把样本送到 PC"，
  *          控制类命令留给后面的界面按键——少一套状态机就少一类故障。
  *
  *          样本载荷（26 字节）：t_us_lo(4) t_us_hi(2) src(1) seq(2) q0(1) v[4](各 4)
  *          时间戳是单调 48 位微秒（DWT 的 32 位周期计数 25.6 秒就回绕，
  *          直接发微秒低位会让接收端分不清回绕与落后）。
  *          整帧 35 字节，200 Hz 下约 7 KB/s，115200（11.5 KB/s）有余量。
  *
  *          发送不阻塞：写进串口的中断环形缓冲，满了就丢并计数。
  ******************************************************************************
  */

#ifndef APP_PROTO_H_
#define APP_PROTO_H_

#include <stdint.h>

#include "app/sampler.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PROTO_SYNC0     0xA5u
#define PROTO_SYNC1     0x5Au
#define PROTO_TYPE_SAMPLE 0x01u
#define PROTO_TYPE_STATUS 0x02u
#define PROTO_TYPE_BLOCK  0x10u    /* 日志块切片：块号(2) + 偏移(2) + 长度(2) + 数据 */
#define PROTO_SAMPLE_LEN  26u
/* 单帧载荷上限：块切片是 6 + 512 = 518 字节，所以缓冲要按它来。
 * （早先按样本帧的 24 字节留了 256，块切片全被判"超长"丢弃，
 *   表现为导出时一个块都发不出去、overflow 与切片数同步上涨。） */
#define PROTO_PAYLOAD_MAX 518u
#define PROTO_FRAME_MAX   (5u + PROTO_PAYLOAD_MAX + 4u)

/** @brief 打开/关闭采集卡输出（关闭时只计数不乱发） */
void Proto_SetEnabled(int on);

/**
  * @brief 只暂停/恢复"采样帧流"（块帧、状态帧照发）
  * @note  日志导出时必须暂停采样流，否则 2 KB 的串口环形缓冲会被持续填满，
  *        导出等不到连续空间；但导出本身也走这套帧协议，不能整个关掉
  *        （第一版就是整个关掉，结果导出帧全被丢弃，PC 一个字节都收不到）。
  */
void Proto_SetSampleStream(int on);

/** @brief 把一条样本打成帧发出去 */
void Proto_SendSample(const samp_msg_t *msg);

/** @brief 发一条状态帧（文本，方便 PC 端看板子自报家门） */
void Proto_SendStatus(const char *text);

/** @brief 发一片日志块（PC 端按块号+偏移拼回去） */
void Proto_SendBlockChunk(uint32_t block_index, uint32_t offset,
                          const uint8_t *data, uint32_t len);

/**
  * @brief 打开/关闭"顺手写 Flash 日志"
  * @note  打开后每一帧除了发串口，也原样写进 W25Q64 上的日志——
  *        线上格式与落盘格式完全一致，PC 端一份解析代码两处通用。
  */
void Proto_SetLogging(int on);

/* ---------------------------------------------- 供 tools/verify-acquire.py 读 */
extern volatile uint32_t g_proto_frames;    /* 已发帧数 */
extern volatile uint32_t g_proto_bytes;     /* 已发字节数 */
extern volatile uint32_t g_proto_overflow;  /* 串口缓冲满导致丢帧的次数 */
extern volatile int32_t  g_proto_enabled;

#ifdef __cplusplus
}
#endif

#endif /* APP_PROTO_H_ */
