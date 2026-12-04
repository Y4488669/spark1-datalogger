/**
  ******************************************************************************
  * @file    proto.c
  * @brief   采集卡帧协议的编码与发送（见 proto.h）
  ******************************************************************************
  */

#include <string.h>

#include "app/proto.h"

#include "board/uart.h"
#include "core/crc32.h"

volatile uint32_t g_proto_frames;
volatile uint32_t g_proto_bytes;
volatile uint32_t g_proto_overflow;
volatile int32_t  g_proto_enabled;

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
    static uint8_t frame[7u + 256u];
    uint32_t crc;
    uint32_t total;

    if (g_proto_enabled == 0) {
        return;
    }
    if (len > 256u) {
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
}

void Proto_SendSample(const samp_msg_t *msg)
{
    uint8_t p[PROTO_SAMPLE_LEN];

    if (msg == NULL) {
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
