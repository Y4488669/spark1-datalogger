/**
  ******************************************************************************
  * @file    cfg_test.c
  * @brief   配置持久化自检：追加、加载、坏记录回退、写满擦除
  *
  *          不启动 uC/OS-II：Flash 编程会停住取指，放在裸机里测最干净。
  ******************************************************************************
  */

#include <stdint.h>

#include "stm32f4xx_hal.h"

#include "board/board.h"
#include "board/cfg_store.h"
#include "board/delay.h"
#include "board/uart.h"

/* ------------------------------------------------ 供 tools/verify-cfg.sh 读 */
volatile int32_t  g_t_empty_ok;
volatile int32_t  g_t_roundtrip_ok;
volatile uint32_t g_t_last_value;
volatile int32_t  g_t_torn_ok;
volatile uint32_t g_t_saves;
volatile int32_t  g_t_after_erase_ok;
volatile uint32_t g_t_erases;
volatile int32_t  g_t_done;

typedef struct {
    uint32_t value;
    uint32_t tag;
} rec_t;

void SysTick_Handler(void)
{
    HAL_IncTick();
}

/** @brief 写一条头正确、CRC 故意错的记录（模拟掉电写了半条） */
static void write_torn_record(uint32_t addr)
{
    uint32_t words[4];

    words[0] = 0x46433153u;         /* magic */
    words[1] = 0xDEADu;             /* seq */
    words[2] = 8u;                  /* len */
    words[3] = 0x12345678u;         /* 故意错误的 CRC */

    (void)HAL_FLASH_Unlock();
    for (uint32_t i = 0; i < 6u; i++) {
        (void)HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD, addr + (i * 4u),
                               (i < 4u) ? words[i] : 0u);
    }
    (void)HAL_FLASH_Lock();
}

int main(void)
{
    rec_t rec;
    rec_t out;
    uint32_t len = 0u;
    int rc;

    Board_Init();

    /* 1. 擦除后应为空 */
    (void)Cfg_Wipe();
    rc = Cfg_Load(&out, sizeof(out), &len);
    g_t_empty_ok = (rc == CFG_ERR_EMPTY) ? 1 : 0;

    /* 2. 写三条，最后一条应胜出 */
    for (uint32_t i = 1u; i <= 3u; i++) {
        rec.value = i * 111u;
        rec.tag = i;
        (void)Cfg_Save(&rec, sizeof(rec));
    }
    rc = Cfg_Load(&out, sizeof(out), &len);
    g_t_roundtrip_ok = ((rc == CFG_OK) && (len == sizeof(rec)) &&
                        (out.value == 333u) && (out.tag == 3u)) ? 1 : 0;
    g_t_last_value = out.value;

    /* 3. 在最后一条后面写一条坏记录，加载应回退到 value=333
     *    每条记录 16 字节头 + 8 字节数据（len=8 对齐后仍是 8）= 24 字节 */
    write_torn_record(CFG_SECTOR_ADDR + (3u * 24u));
    rc = Cfg_Load(&out, sizeof(out), &len);
    g_t_torn_ok = ((rc == CFG_OK) && (out.value == 333u) && (g_cfg_torn_seen != 0)) ? 1 : 0;

    /* 4. 连续写直到触发扇区擦除，之后仍应读到最新一条
     *    擦除计数要用基线比较：前面的 Cfg_Wipe() 已经计过一次 */
    {
        uint32_t i;
        uint32_t erases_before = g_cfg_erases;
        const uint32_t max_tries = 2000u;
        /* 用 200 字节的大记录，一条占 216 字节：128 KB / 216 ≈ 606 条就会写满，
         * 比 24 字节的小记录快一个数量级 */
        static uint8_t big[200];

        for (i = 0u; i < max_tries; i++) {
            big[0] = (uint8_t)i;
            big[1] = (uint8_t)(i >> 8);
            big[2] = (uint8_t)(i >> 16);
            big[3] = (uint8_t)(i >> 24);
            if (Cfg_Save(big, sizeof(big)) != CFG_OK) {
                break;
            }
            if (g_cfg_erases > erases_before) {
                break;                  /* 刚经历过一次擦除 */
            }
        }
        g_t_saves = i + 1u;

        /* 擦除后扇区里只剩刚写下的这一条，读回来的前 4 字节应是 i。
         * 注意读回缓冲要够大：这条记录是 200 字节，用 8 字节缓冲会返回
         * CFG_ERR_PARAM（第一版就是这么误判的）。 */
        {
            static uint8_t rb[200];

            rc = Cfg_Load(rb, sizeof(rb), &len);
            if ((rc == CFG_OK) && (len == sizeof(big))) {
                const uint8_t *p = rb;
                uint32_t v = (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
                             ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);

                g_t_after_erase_ok = (v == i) ? 1 : 0;
            }
        }
    }

    g_t_erases = g_cfg_erases;
    g_t_done = 1;

    Log_Printf("cfg: empty=%ld rt=%ld torn=%ld after_erase=%ld saves=%lu erases=%lu\n",
               (long)g_t_empty_ok, (long)g_t_roundtrip_ok, (long)g_t_torn_ok,
               (long)g_t_after_erase_ok, (unsigned long)g_t_saves,
               (unsigned long)g_t_erases);

    for (;;) {
        Delay_Ms(500u);
    }
}
