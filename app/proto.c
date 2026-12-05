/**
  ******************************************************************************
  * @file    proto.c
  * @brief   采集卡帧协议的编码与发送（见 proto.h）
  ******************************************************************************
  */

#include <string.h>

#include "app/proto.h"
#include "app/app_cfg.h"        /* PROTO_ENABLE_AT_BOOT */

#include "board/uart.h"
#include "app/log_store.h"
#include "core/crc32.h"
#include "core/init.h"

volatile uint32_t g_proto_frames;
volatile uint32_t g_proto_bytes;
volatile uint32_t g_proto_overflow;
volatile int32_t  g_proto_enabled;
static int32_t    s_logging_enabled;
static int32_t    s_sample_stream = 1;
volatile uint32_t g_proto_logged;       /* 写进 Flash 日志的帧数 */

void Proto_SetEnabled(int on)
{
    g_proto_enabled = (on != 0) ? 1 : 0;
}

/**
  * @brief 发一帧：sync + type + len + payload + crc32（小端）
  * @note  整帧先拼进本地缓冲，**先判空间再写**。
  *        第一版是"写头 → 写载荷 → 写尾"三段落，环形缓冲中途写满时
  *        总线上会留下半截帧，接收端记成 CRC 错与序号断号（实测每秒 0.5%）。
  *        现在空间不够就整帧丢掉，只计数，不产生残帧。
  */
static void proto_send(uint8_t type, const uint8_t *payload, uint16_t len)
{
    static uint8_t frame[5u + PROTO_PAYLOAD_MAX + 4u];
    uint32_t crc;
    uint32_t total;

    if (g_proto_enabled == 0) {
        return;
    }
    if (len > PROTO_PAYLOAD_MAX) {
        g_proto_overflow++;
        return;
    }

    frame[0] = PROTO_SYNC0;
    frame[1] = PROTO_SYNC1;
    frame[2] = type;
    frame[3] = (uint8_t)(len & 0xFFu);
    frame[4] = (uint8_t)(len >> 8);
    if ((payload != NULL) && (len > 0u)) {
        for (uint16_t i = 0; i < len; i++) {
            frame[5u + i] = payload[i];
        }
    }

    /* CRC 覆盖 type + len + payload */
    crc = Crc32(&frame[2], (uint32_t)len + 3u);
    frame[5u + len + 0u] = (uint8_t)(crc);
    frame[5u + len + 1u] = (uint8_t)(crc >> 8);
    frame[5u + len + 2u] = (uint8_t)(crc >> 16);
    frame[5u + len + 3u] = (uint8_t)(crc >> 24);

    total = 5u + (uint32_t)len + 4u;
    if (UART_TxFree() < total) {
        g_proto_overflow++;
        return;
    }

    (void)UART_Write(frame, total);
    g_proto_frames++;
    g_proto_bytes += total;

    /* 同一份字节也写进 Flash 日志：串口与落盘格式一致，
     * PC 端用同一个解析器就能读两处数据 */
    if (s_logging_enabled != 0) {
        if (Log_Append(frame, total) == 0) {
            g_proto_logged++;
        }
    }
}

void Proto_SendSample(const samp_msg_t *msg)
{
    uint8_t p[PROTO_SAMPLE_LEN];

    if ((msg == NULL) || (s_sample_stream == 0)) {
        return;
    }

    p[0] = (uint8_t)(msg->t_us);
    p[1] = (uint8_t)(msg->t_us >> 8);
    p[2] = (uint8_t)(msg->t_us >> 16);
    p[3] = (uint8_t)(msg->t_us >> 24);
    p[4] = (uint8_t)(msg->t_hi);
    p[5] = (uint8_t)(msg->t_hi >> 8);
    p[6] = msg->src;
    p[7] = (uint8_t)(msg->seq & 0xFFu);
    p[8] = (uint8_t)(msg->seq >> 8);
    p[9] = msg->q0;
    for (int i = 0; i < 4; i++) {
        const int32_t v = msg->v[i];

        p[10 + (i * 4) + 0] = (uint8_t)(v);
        p[10 + (i * 4) + 1] = (uint8_t)(v >> 8);
        p[10 + (i * 4) + 2] = (uint8_t)(v >> 16);
        p[10 + (i * 4) + 3] = (uint8_t)(v >> 24);
    }

    proto_send(PROTO_TYPE_SAMPLE, p, (uint16_t)sizeof(p));
}

void Proto_SendStatus(const char *text)
{
    if (text == NULL) {
        return;
    }
    proto_send(PROTO_TYPE_STATUS, (const uint8_t *)text, (uint16_t)strlen(text));
}

void Proto_SetLogging(int on)
{
    s_logging_enabled = (on != 0) ? 1 : 0;
}

void Proto_SetSampleStream(int on)
{
    s_sample_stream = (on != 0) ? 1 : 0;
}

void Proto_SendBlockChunk(uint32_t block_index, uint32_t offset,
                          const uint8_t *data, uint32_t len)
{
    /* 静态缓冲，不放栈上：这个函数由输出任务调用，而那个任务的栈只有 1 KB，
     * 518 字节的局部数组会直接把栈压穿（实测表现为串口状态机彻底错乱）。 */
    static uint8_t p[6 + 512];

    if ((data == NULL) || (len > 512u)) {
        return;
    }
    p[0] = (uint8_t)(block_index);
    p[1] = (uint8_t)(block_index >> 8);
    p[2] = (uint8_t)(offset);
    p[3] = (uint8_t)(offset >> 8);
    p[4] = (uint8_t)(len);
    p[5] = (uint8_t)(len >> 8);
    for (uint32_t i = 0; i < len; i++) {
        p[6u + i] = data[i];
    }
    proto_send(PROTO_TYPE_BLOCK, p, (uint16_t)(6u + len));
}

/* ---------------------------------------------------------------- 启动注册 */
/* 采集卡默认开着（PROTO_ENABLE_AT_BOOT）：PC 端接上 tools/dl_acquire.py 就有帧。
 * 关掉它的理由只有一个——调试时乱发的帧会淹掉串口日志。 */

static int proto_init(void)
{
#if PROTO_ENABLE_AT_BOOT
    Proto_SetEnabled(1);
#else
    Proto_SetEnabled(0);
#endif
    return 0;
}
SYS_INIT(proto_init, APPLICATION, 40);
