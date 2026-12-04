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
#define PROTO_SAMPLE_LEN  26u
#define PROTO_FRAME_MAX   (7u + PROTO_SAMPLE_LEN)     /* 同步2+类型1+长度2+载荷+crc4 */

/** @brief 打开/关闭采集卡输出（关闭时只计数不乱发） */
void Proto_SetEnabled(int on);

/** @brief 把一条样本打成帧发出去 */
void Proto_SendSample(const samp_msg_t *msg);

/** @brief 发一条状态帧（文本，方便 PC 端看板子自报家门） */
void Proto_SendStatus(const char *text);

/* ---------------------------------------------- 供 tools/verify-acquire.py 读 */
extern volatile uint32_t g_proto_frames;    /* 已发帧数 */
extern volatile uint32_t g_proto_bytes;     /* 已发字节数 */
extern volatile uint32_t g_proto_overflow;  /* 串口缓冲满导致丢帧的次数 */
extern volatile int32_t  g_proto_enabled;

#ifdef __cplusplus
}
#endif

#endif /* APP_PROTO_H_ */
