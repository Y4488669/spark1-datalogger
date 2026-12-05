/**
  ******************************************************************************
  * @file    log_store.c
  * @brief   掉电安全追加日志（见 log_store.h）
  ******************************************************************************
  */

#include <string.h>

#include "app/log_store.h"

#include "board/delay.h"
#include "board/uart.h"
#include "core/crc32.h"
#include "core/init.h"

#include "device/device.h"
#include "app/proto.h"
#include "board/devices.h"          /* dev_w25q */
#include "device/flash/w25q.h"

volatile uint32_t g_log_blocks_valid;
volatile uint32_t g_log_next_seq;
volatile uint32_t g_log_written_blocks;
volatile uint32_t g_log_wrapped;
volatile uint32_t g_log_bytes;
volatile int32_t  g_log_flush_status;
volatile uint32_t g_log_tail_addr;
volatile uint32_t g_log_dump_cmds;
volatile uint32_t g_log_dump_aborted;   /* 对端不再收（串口没人读）而中止的次数 */
/* 导出走到哪一步（排障用）：1 进入 2 逐块 3 等串口空间 4 发切片 5 收尾 */
volatile uint32_t g_log_dump_stage;
volatile uint32_t g_log_dump_blocks;
volatile uint32_t g_log_dump_hdr_bad;
volatile uint32_t g_log_dump_crc_bad;
volatile uint32_t g_log_dump_scanned;
volatile uint32_t g_log_dump_chunks;
volatile uint32_t g_log_ring_dropped;
volatile uint32_t g_log_high_water;

/* 生产者（输出任务）→ 消费者（日志任务）之间的字节环。
 * 8 KB ≈ 1.1 秒的采样量，足以吸收一次 4 KB 块的擦写（约 86 ms）。 */
#define LOG_RING_SIZE 8192u
static volatile uint8_t  s_ring[LOG_RING_SIZE];
static volatile uint32_t s_ring_head;
static volatile uint32_t s_ring_tail;
volatile uint32_t g_log_block_count;

/* 当前块的 RAM 缓冲：攒满一块才落盘，减少擦写次数 */
static uint8_t  s_block[LOG_BLOCK_SIZE];
static uint32_t s_fill;             /* 缓冲里已有多少数据（不含块头） */
static uint32_t s_next_block;       /* 下一个要写的块号 */
static uint32_t s_seq;              /* 下一个块的序号 */
static struct log_store_cfg s_cfg;

/** @brief 块头（16 字节，小端） */
struct log_block_hdr {
    uint32_t magic;
    uint32_t seq;
    uint32_t len;
    uint32_t crc;
};

static uint32_t block_addr(uint32_t index)
{
    return s_cfg.base_addr + (index * LOG_BLOCK_SIZE);
}

/**
  * @brief 读一个块的头
  * @param verify_crc 1 = 连数据区一起校验（读一整块，约 4 KB SPI）
  * @return 1 = 有效
  * @note  扫描时只读 16 字节头（2048 块约 60 ms）；读数据时再校验 CRC。
  *        每次上电都校验全部 8 MB 要 6 秒，启动体验不能这么用。
  */
static int log_read_header(uint32_t index, struct log_block_hdr *hdr, int verify_crc)
{
    if (w25q_read(&dev_w25q, block_addr(index), (uint8_t *)hdr, sizeof(*hdr)) != 0) {
        return 0;
    }
    if ((hdr->magic != LOG_MAGIC) || (hdr->len > LOG_PAYLOAD_SIZE)) {
        return 0;
    }
    if (verify_crc == 0) {
        return 1;
    }

    /* 校验数据区 CRC：块头是最后写的，正常情况下一定对；
     * 万一位翻转/擦除没干净，这里能挡住，不让坏块混进来 */
    {
        static uint8_t tmp[256];
        uint32_t crc = 0xFFFFFFFFu;
        uint32_t done = 0u;

        while (done < hdr->len) {
            uint32_t n = hdr->len - done;

            if (n > sizeof(tmp)) {
                n = sizeof(tmp);
            }
            if (w25q_read(&dev_w25q, block_addr(index) + LOG_HEADER_SIZE + done,
                          tmp, n) != 0) {
                return 0;
            }
            crc = Crc32_Update(crc, tmp, n);
            done += n;
        }
        crc ^= 0xFFFFFFFFu;
        if (crc != hdr->crc) {
            return 0;
        }
    }
    return 1;
}

int Log_Init(const struct log_store_cfg *cfg)
{
    struct log_block_hdr hdr;
    uint32_t valid = 0u;
    uint32_t newest_seq = 0u;
    uint32_t newest_idx = 0u;
    int found = 0;

    if ((cfg == NULL) || (cfg->block_count == 0u) ||
        (cfg->base_addr % LOG_BLOCK_SIZE != 0u)) {
        return -1;
    }
    s_cfg = *cfg;
    s_fill = 0u;

    for (uint32_t i = 0; i < cfg->block_count; i++) {
        if (log_read_header(i, &hdr, 0) == 0) {
            continue;
        }
        valid++;
        if ((found == 0) || (hdr.seq > newest_seq)) {
            newest_seq = hdr.seq;
            newest_idx = i;
            found = 1;
        }
    }

    g_log_blocks_valid = valid;
    g_log_block_count = cfg->block_count;

    if (found == 0) {
        s_next_block = 0u;
        s_seq = 1u;
    } else {
        s_next_block = (newest_idx + 1u) % cfg->block_count;
        s_seq = newest_seq + 1u;
    }
    g_log_next_seq = s_seq;
    g_log_tail_addr = block_addr(s_next_block);

    Log_Printf("log: 扫描到 %lu 个有效块，从块 %lu（地址 0x%06lx）继续，seq=%lu\n",
               (unsigned long)valid, (unsigned long)s_next_block,
               (unsigned long)g_log_tail_addr, (unsigned long)s_seq);
    return 0;
}

/** @brief 把一个块落盘：擦除 → 写数据 → 最后写块头 */
static int log_flush_block(void)
{
    uint32_t addr = block_addr(s_next_block);
    struct log_block_hdr hdr;
    uint32_t words_offset;

    if (s_fill == 0u) {
        return 0;
    }

    /* 1. 擦除（环形覆盖时这一步会把最旧的块清掉） */
    if (w25q_sector_erase(&dev_w25q, addr) != 0) {
        g_log_flush_status = -1;
        return -1;
    }

    /* 2. 写数据区
     *
     * 页编程要求"不跨 256 字节页边界"，而数据区从块头之后 +16 开始，
     * 所以第一页只能写 240 字节。**循环必须按实际写入的长度推进**：
     * 原先写的是 `off += W25Q_PAGE_SIZE`，于是每页漏掉 16 字节
     * （一个块 4080 字节漏 240 字节，CRC 直接对不上）。 */
    {
        uint32_t off = 0u;

        while (off < s_fill) {
            const uint32_t abs_off = LOG_HEADER_SIZE + off;
            uint32_t page_left = W25Q_PAGE_SIZE - (abs_off % W25Q_PAGE_SIZE);
            uint32_t n = s_fill - off;

            if (n > page_left) {
                n = page_left;
            }
            if (w25q_page_program(&dev_w25q, addr + abs_off, &s_block[off], n) != 0) {
                g_log_flush_status = -2;
                return -1;
            }
            off += n;
        }
    }

    /* 3. 最后写块头：这一步成功，整块才算有效 */
    hdr.magic = LOG_MAGIC;
    hdr.seq = s_seq;
    hdr.len = s_fill;
    hdr.crc = Crc32(s_block, s_fill);

    for (words_offset = 0u; words_offset < LOG_HEADER_SIZE; words_offset += 4u) {
        const uint8_t *p = ((const uint8_t *)&hdr) + words_offset;
        /* 块头 16 字节在同一个 256 字节页里，一次写完 */
        if (w25q_page_program(&dev_w25q, addr + words_offset, p, 4u) != 0) {
            g_log_flush_status = -3;
            return -1;
        }
    }

    g_log_written_blocks++;
    g_log_bytes += s_fill;
    g_log_flush_status = 0;

    s_fill = 0u;
    s_seq++;
    s_next_block++;
    if (s_next_block >= s_cfg.block_count) {
        s_next_block = 0u;
        g_log_wrapped++;
    }
    g_log_next_seq = s_seq;
    g_log_tail_addr = block_addr(s_next_block);
    return 0;
}

int Log_Append(const uint8_t *data, size_t len)
{
    const uint32_t used = (s_ring_head + LOG_RING_SIZE - s_ring_tail) % LOG_RING_SIZE;
    uint32_t rc = 0u;

    if ((data == NULL) || (len == 0u)) {
        return -1;
    }
    if (used > g_log_high_water) {
        g_log_high_water = used;
    }
    if ((LOG_RING_SIZE - 1u - used) < len) {
        g_log_ring_dropped += len;          /* 环满：丢弃，绝不阻塞采样路径 */
        return -1;
    }

    for (size_t i = 0; i < len; i++) {
        s_ring[s_ring_head] = data[i];
        s_ring_head = (s_ring_head + 1u) % LOG_RING_SIZE;
    }
    (void)rc;
    return 0;
}

uint32_t Log_Pending(void)
{
    return (s_ring_head + LOG_RING_SIZE - s_ring_tail) % LOG_RING_SIZE;
}

void Log_Service(void)
{
    uint32_t guard = 0u;

    /* 把环里的数据搬进当前块；装满一块就落盘（这一步会阻塞约 86 ms，
     * 但发生在这个最低优先级的任务里，不影响采样与输出） */
    while ((s_ring_tail != s_ring_head) && (guard < (LOG_RING_SIZE * 2u))) {
        const uint32_t room = LOG_PAYLOAD_SIZE - s_fill;
        uint32_t n = 0u;

        guard++;
        while ((s_ring_tail != s_ring_head) && (n < room)) {
            s_block[s_fill + n] = s_ring[s_ring_tail];
            s_ring_tail = (s_ring_tail + 1u) % LOG_RING_SIZE;
            n++;
        }
        s_fill += n;

        if (s_fill >= LOG_PAYLOAD_SIZE) {
            if (log_flush_block() != 0) {
                return;
            }
        }
    }
}

int Log_Sync(void)
{
    return log_flush_block();
}

uint32_t Log_BlockCount(void)
{
    return s_cfg.block_count;
}

int Log_ReadBlock(uint32_t index, uint8_t *buf, uint32_t *out_len)
{
    struct log_block_hdr hdr;

    if ((buf == NULL) || (index >= s_cfg.block_count)) {
        return -1;
    }
    if (log_read_header(index, &hdr, 1) == 0) {
        return -1;
    }
    if (w25q_read(&dev_w25q, block_addr(index) + LOG_HEADER_SIZE, buf, hdr.len) != 0) {
        return -1;
    }
    if (out_len != NULL) {
        *out_len = hdr.len;
    }
    return 0;
}

uint32_t Log_Dump(uint32_t max_blocks)
{
    static uint8_t blk[LOG_PAYLOAD_SIZE];
    const uint32_t total = (max_blocks == 0u) ? s_cfg.block_count : max_blocks;
    uint32_t sent = 0u;

    g_log_dump_cmds++;

    /* 导出期间：暂停实时帧流、关掉"顺手落盘"。
     * 不暂停的话，采样流会持续把 2 KB 的串口环形缓冲填得快满，
     * 这里的"等空间"永远等不到 512 字节的连续空闲——第一版就是这么死锁的
     * （命令收到了，但一个块都没发出去）。 */
    Proto_SetSampleStream(0);
    Proto_SetLogging(0);
    Log_Printf("log: 开始导出（最多 %lu 块）\n", (unsigned long)total);

    g_log_dump_scanned = 0u;
    g_log_dump_chunks = 0u;
    g_log_dump_stage = 1u;

    for (uint32_t i = 0u; (i < s_cfg.block_count) && (sent < total); i++) {
        uint32_t len = 0u;
        int rc;

        g_log_dump_scanned++;
        rc = Log_ReadBlock(i, blk, &len);

        if (rc != 0) {
            /* 分开记两种失败：块头不存在（空块）vs CRC 不过（数据坏了） */
            struct log_block_hdr hdr;

            if (log_read_header(i, &hdr, 0) == 0) {
                g_log_dump_hdr_bad++;
            } else {
                g_log_dump_crc_bad++;
            }
            continue;
        }

        /* 按 512 字节切片发：串口环形缓冲只有 2 KB，切片要等它有空间 */
        for (uint32_t off = 0u; off < len; off += 512u) {
            uint32_t n = len - off;

            if (n > 512u) {
                n = 512u;
            }
            /* 等串口缓冲腾出空间（每片约 45 ms @115200），期间让出 CPU。
             *
             * 超时 = 对端已经不收了（PC 端脚本退出、USB 断开、或没人跑
             * tools/log_dump.py）。这时必须**整次导出收手**：只放弃当前这一片
             * 是没用的——下一片照样等满 1 秒，几百块下来就是把输出任务
             * 按小时级卡死，队列灌满、日志停写、界面还在跑，看着像"板子卡在
             * 某个里"。2026-12-01 实测就是这样挂住的。 */
            {
                uint32_t waited = 0u;

                g_log_dump_stage = 3u;
                while (UART_TxFree() < (n + 32u)) {
                    Delay_Ms(2u);
                    waited++;
                    if (waited > 500u) {        /* 1 秒还腾不出来：对端跑了 */
                        g_log_dump_aborted++;
                        goto dump_done;
                    }
                }
            }
            g_log_dump_stage = 4u;
            Proto_SendBlockChunk(i, off, &blk[off], n);
            g_log_dump_chunks++;
        }
        sent++;
    }

dump_done:
    g_log_dump_stage = 5u;
    if (g_log_dump_aborted != 0u) {
        Log_Printf("log: 导出中止（对端不收）已发 %lu 块\n", (unsigned long)sent);
    } else {
        Log_Printf("log: 导出完成 %lu 块\n", (unsigned long)sent);
    }
    g_log_dump_blocks = sent;
    Proto_SetLogging(1);
    Proto_SetSampleStream(1);       /* 恢复实时帧流 */
    return sent;
}

/* ---------------------------------------------------------------- 启动注册 */
/* 日志的启动扫描（只读块头，约 60 ms）属于日志层，注册在这里。
 * 级别 APPLICATION：等 W25Q64（PRE_KERNEL_2）就绪，又不占设备的初始化名额。
 * base_addr 用 0、长度用整片，等于"8 MB 全给日志"。 */

static int log_store_init(void)
{
    static const struct log_store_cfg cfg = {
        .base_addr   = 0x000000u,
        .block_count = W25Q_SECTOR_COUNT,
    };

    if (!device_is_ready(&dev_w25q) || (Log_Init(&cfg) != 0)) {
        return 0;               /* 不算启动失败：没有日志也能用 */
    }
    Proto_SetLogging(1);
    return 0;
}
SYS_INIT(log_store_init, APPLICATION, 30);
