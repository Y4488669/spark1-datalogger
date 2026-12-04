/**
  ******************************************************************************
  * @file    flash_test.c
  * @brief   W25Q64 自检：JEDEC ID、整扇区读写比对、擦除、忙等待
  *
  *          先只验证"硅片能对话"：读 ID、擦一个扇区、写图案、读回比对。
  *          日志层的块结构测试下一步再加。
  *
  *          结果写进 RAM 全局，由 tools/verify-flash.sh 读取。
  ******************************************************************************
  */

#include <stdint.h>

#include "stm32f4xx_hal.h"

#include "board/board.h"
#include "board/delay.h"
#include "board/devices.h"
#include "board/dwt.h"
#include "board/uart.h"

#include "device/device.h"
#include "app/log_store.h"
#include "device/flash/w25q.h"

/* 自检用的扇区：最后 4 个扇区（不碰日志数据区） */
#define TEST_SECTOR_ADDR   (W25Q_SIZE - (4u * W25Q_SECTOR_SIZE))

/* 日志层用最后 8 个扇区做测试区（真实应用用整片） */
#define LOG_TEST_BLOCKS    8u
#define LOG_TEST_BASE      (W25Q_SIZE - (LOG_TEST_BLOCKS * W25Q_SECTOR_SIZE))

/* ------------------------------------------------ 供 tools/verify-flash.sh 读 */
volatile int32_t  g_f_ready;            /* 设备就绪 */
volatile uint32_t g_f_jedec;            /* 读到的 JEDEC ID */
volatile int32_t  g_f_erase_ok;         /* 擦除后全 0xFF */
volatile int32_t  g_f_write_ok;         /* 页写后读回一致 */
volatile uint32_t g_f_mismatch;         /* 不一致的字节数 */
volatile uint32_t g_f_erase_ms;         /* 一次 4 KB 擦除耗时 */
volatile uint32_t g_f_write_us;         /* 一页 256 B 写入耗时 */
volatile int32_t  g_f_done;

/* 日志层自检（用最后 8 个扇区当测试区） */
volatile int32_t  g_l_init_ok;
volatile int32_t  g_l_append_ok;        /* 追加后能原样读回 */
volatile uint32_t g_l_read_bytes;
volatile uint32_t g_l_mismatch;
volatile int32_t  g_l_blocks;           /* 写下的块数 */
volatile int32_t  g_l_torn_ok;          /* 撕裂块被跳过、从上一块继续 */
volatile int32_t  g_l_resume_ok;        /* 重新 Init 后能续写 */
volatile uint32_t g_l_resume_seq;

void SysTick_Handler(void)
{
    HAL_IncTick();
}

int main(void)
{
    static uint8_t buf[W25Q_SECTOR_SIZE];
    static uint8_t wr[W25Q_PAGE_SIZE];
    uint32_t t0;

    Board_Init();

    g_f_ready = device_is_ready(&dev_w25q) ? 1 : 0;
    g_f_jedec = ((const struct w25q_data *)dev_w25q.data)->jedec_id;

    if (g_f_ready != 0) {
        /* 1. 擦除 → 读回应全 0xFF */
        t0 = DWT_NowCycles();
        if (w25q_sector_erase(&dev_w25q, TEST_SECTOR_ADDR) == 0) {
            g_f_erase_ms = (DWT_NowCycles() - t0) / DWT_CyclesPerUs() / 1000u;
        }
        if (w25q_read(&dev_w25q, TEST_SECTOR_ADDR, buf, sizeof(buf)) == 0) {
            g_f_erase_ok = 1;
            for (uint32_t i = 0; i < sizeof(buf); i++) {
                if (buf[i] != 0xFFu) {
                    g_f_erase_ok = 0;
                    break;
                }
            }
        }

        /* 2. 写两页不同图案，读回逐字节比对
         *    图案刻意让相邻字节不同，避免"地址线接错也读得对" */
        for (uint32_t page = 0u; page < 2u; page++) {
            for (uint32_t i = 0; i < sizeof(wr); i++) {
                wr[i] = (uint8_t)((page * 0xA5u) ^ (uint8_t)i);
            }
            t0 = DWT_NowCycles();
            (void)w25q_page_program(&dev_w25q, TEST_SECTOR_ADDR + (page * W25Q_PAGE_SIZE),
                                    wr, sizeof(wr));
            g_f_write_us = (DWT_NowCycles() - t0) / DWT_CyclesPerUs();
        }

        if (w25q_read(&dev_w25q, TEST_SECTOR_ADDR, buf, 2u * W25Q_PAGE_SIZE) == 0) {
            g_f_mismatch = 0u;
            for (uint32_t page = 0u; page < 2u; page++) {
                for (uint32_t i = 0; i < W25Q_PAGE_SIZE; i++) {
                    const uint8_t expect = (uint8_t)((page * 0xA5u) ^ (uint8_t)i);

                    if (buf[(page * W25Q_PAGE_SIZE) + i] != expect) {
                        g_f_mismatch++;
                    }
                }
            }
            g_f_write_ok = (g_f_mismatch == 0u) ? 1 : 0;
        }

        /* 3. 恢复成擦净状态，别把测试图案留给日志层 */
        (void)w25q_sector_erase(&dev_w25q, TEST_SECTOR_ADDR);
    }

    /* ---------------------------------------------------------------- 日志层 */
    if (g_f_ready != 0) {
        static const struct log_store_cfg cfg = {
            .base_addr   = LOG_TEST_BASE,
            .block_count = LOG_TEST_BLOCKS,
        };
        static uint8_t rb[LOG_BLOCK_SIZE];
        static uint8_t payload[LOG_PAYLOAD_SIZE];

        /* 先清空测试区（8 个扇区 × 54 ms ≈ 0.5 秒） */
        for (uint32_t i = 0u; i < LOG_TEST_BLOCKS; i++) {
            (void)w25q_sector_erase(&dev_w25q,
                                    LOG_TEST_BASE + (i * LOG_BLOCK_SIZE));
        }

        g_l_init_ok = (Log_Init(&cfg) == 0) ? 1 : 0;

        /* 灌两个整块的数据（第 2 块故意只灌一半，留着测"未满块不落盘"） */
        for (uint32_t i = 0u; i < sizeof(payload); i++) {
            payload[i] = (uint8_t)(i * 7u + 3u);
        }
        for (uint32_t blk = 0u; blk < 2u; blk++) {
            for (uint32_t i = 0u; i < sizeof(payload); i++) {
                payload[i] = (uint8_t)((i * 7u) + (blk * 13u) + 3u);
            }
            (void)Log_Append(payload, sizeof(payload));
        }
        (void)Log_Sync();               /* 把第二个半块也落盘 */

        g_l_blocks = (int32_t)g_log_written_blocks;

        /* 读回第 0 块的数据区，逐字节比对 */
        if (w25q_read(&dev_w25q, LOG_TEST_BASE + LOG_HEADER_SIZE, rb,
                      LOG_PAYLOAD_SIZE) == 0) {
            g_l_read_bytes = LOG_PAYLOAD_SIZE;
            g_l_mismatch = 0u;
            for (uint32_t i = 0u; i < LOG_PAYLOAD_SIZE; i++) {
                const uint8_t expect = (uint8_t)((i * 7u) + 3u);

                if (rb[i] != expect) {
                    g_l_mismatch++;
                }
            }
            g_l_append_ok = (g_l_mismatch == 0u) ? 1 : 0;
        }

        /* 撕裂块：在"下一块"里写数据但故意不写块头（模拟写数据时断电），
         * 然后重新 Init —— 应该跳过它，从上一块之后继续 */
        {
            const uint32_t torn_addr =
                LOG_TEST_BASE + (((g_log_wrapped == 0u) ? (uint32_t)g_l_blocks : 0u)
                                 * LOG_BLOCK_SIZE);
            uint8_t junk[64];

            for (uint32_t i = 0u; i < sizeof(junk); i++) {
                junk[i] = (uint8_t)(0x5Au ^ i);
            }
            (void)w25q_sector_erase(&dev_w25q, torn_addr);
            (void)w25q_page_program(&dev_w25q, torn_addr + LOG_HEADER_SIZE,
                                    junk, sizeof(junk));

            g_l_resume_seq = g_log_next_seq;
            g_l_init_ok = (Log_Init(&cfg) == 0) ? g_l_init_ok : 0;
            /* Init 后序号应当就是刚才的 next_seq（撕裂块没有块头，不算数） */
            g_l_torn_ok = (g_log_next_seq == g_l_resume_seq) ? 1 : 0;

            /* 再写一块，确认能接着写下去 */
            for (uint32_t i = 0u; i < sizeof(payload); i++) {
                payload[i] = (uint8_t)(i ^ 0x33u);
            }
            (void)Log_Append(payload, sizeof(payload));
            (void)Log_Sync();

            if (w25q_read(&dev_w25q, torn_addr + LOG_HEADER_SIZE, rb,
                          LOG_PAYLOAD_SIZE) == 0) {
                g_l_resume_ok = 1;
                for (uint32_t i = 0u; i < LOG_PAYLOAD_SIZE; i++) {
                    if (rb[i] != (uint8_t)(i ^ 0x33u)) {
                        g_l_resume_ok = 0;
                        break;
                    }
                }
            }
        }

        /* 收尾：擦掉测试区，别把测试数据留给真正的日志 */
        for (uint32_t i = 0u; i < LOG_TEST_BLOCKS; i++) {
            (void)w25q_sector_erase(&dev_w25q,
                                    LOG_TEST_BASE + (i * LOG_BLOCK_SIZE));
        }
    }

    g_f_done = 1;
    Log_Printf("w25q: ready=%ld jedec=0x%06lx erase=%ld(%lums) write=%ld(%luus) bad=%lu\n",
               (long)g_f_ready, (unsigned long)g_f_jedec, (long)g_f_erase_ok,
               (unsigned long)g_f_erase_ms, (long)g_f_write_ok,
               (unsigned long)g_f_write_us, (unsigned long)g_f_mismatch);
    Log_Printf("log: init=%ld append=%ld(坏 %lu) 块=%ld 撕裂=%ld 续写=%ld\n",
               (long)g_l_init_ok, (long)g_l_append_ok, (unsigned long)g_l_mismatch,
               (long)g_l_blocks, (long)g_l_torn_ok, (long)g_l_resume_ok);

    for (;;) {
        Delay_Ms(500u);
    }
}
