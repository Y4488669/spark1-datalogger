/**
  ******************************************************************************
  * @file    log_store.h
  * @brief   板载 W25Q64 上的掉电安全追加日志
  *
  *          为什么能抗断电：**块头最后写**。
  *            4 KB 块 = 16 字节块头 + 4080 字节数据
  *            写入顺序：擦扇区 → 编程数据 → 最后编程块头（magic + seq + len + crc32）
  *          断电发生在擦除或写数据阶段时，块头不存在或残缺 → 该块被判为无效，
  *          重启后从上一块末尾继续。代价最多丢一个块（4 KB ≈ 0.6 秒采样）。
  *
  *          空间用满后按环形覆盖：擦掉序号最小的块，写序号 +1 的新块。
  ******************************************************************************
  */

#ifndef APP_LOG_STORE_H_
#define APP_LOG_STORE_H_

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define LOG_BLOCK_SIZE      4096u
#define LOG_HEADER_SIZE     16u
#define LOG_PAYLOAD_SIZE    (LOG_BLOCK_SIZE - LOG_HEADER_SIZE)
#define LOG_MAGIC           0x474C3153u     /* "S1LG" */

/** @brief 初始化参数 */
struct log_store_cfg {
    uint32_t base_addr;     /* Flash 里的起始地址（必须是 4 KB 对齐） */
    uint32_t block_count;   /* 用多少个 4 KB 块 */
};

/**
  * @brief 扫描已有块，找到写入位置（掉电续写就是靠它）
  * @return 0 成功；-1 Flash 不可用
  * @note  扫描要读每个块的头，2048 块约 60~100 ms，放在启动阶段做。
  */
int Log_Init(const struct log_store_cfg *cfg);

/**
  * @brief 追加一段数据（**只写 RAM 环缓冲，不碰 Flash**）
  * @return 0 成功入环；-1 环满（丢弃并计数）
  * @note  实际落盘由 Log_Service() 在独立任务里做。这样采样与输出任务永远不会
  *        被 4 KB 块擦写（一次约 86 ms）挡住——早先在输出任务里直接落盘，
  *        队列溢出了 4 帧、序号断号 14 次。
  */
int Log_Append(const uint8_t *data, size_t len);

/**
  * @brief 把环缓冲里的数据搬进块缓冲，攒满就落盘
  * @note  由最低优先级的日志任务周期性调用（见 app/sampler.c 的 Task_Log）。
  */
void Log_Service(void);

/** @brief 环缓冲里还有多少字节没落盘（排障用） */
uint32_t Log_Pending(void);

/** @brief 强制把当前块落盘（正常关机或需要立刻可见时用） */
int Log_Sync(void);

/** @brief 当前配置里有多少块 */
uint32_t Log_BlockCount(void);

/**
  * @brief 读一个块的数据区并校验 CRC
  * @param index 块号
  * @param buf   至少 LOG_PAYLOAD_SIZE 字节
  * @param out_len 实际数据长度
  * @return 0 有效（CRC 通过）；-1 该块无效
  * @note  扫描阶段只读块头（2048 块 × 20 字节 ≈ 60 ms）；CRC 留到真正读数据时
  *        才算，否则每次上电都要把 8 MB 读一遍（约 6 秒）。
  */
int Log_ReadBlock(uint32_t index, uint8_t *buf, uint32_t *out_len);

/**
  * @brief 通过串口把日志导出去（PC 端 tools/log_dump.py 接收）
  * @param max_blocks 最多导多少个块；0 = 全部
  * @return 成功导出的块数
  * @note  8 MB 按 115200 要传 12 分钟，所以验证时只导前若干块。
  */
uint32_t Log_Dump(uint32_t max_blocks);

/* ---------------------------------------------- 供 tools/verify-flash.sh 读 */
extern volatile uint32_t g_log_blocks_valid;    /* 扫描时发现的有效块数 */
extern volatile uint32_t g_log_next_seq;        /* 下一个要写的块序号 */
extern volatile uint32_t g_log_written_blocks;  /* 本次运行写下的块数 */
extern volatile uint32_t g_log_wrapped;         /* 环形覆盖次数 */
extern volatile uint32_t g_log_bytes;           /* 本次运行写入数据的字节数 */
extern volatile int32_t  g_log_flush_status;    /* 最近一次落盘的结果 */
extern volatile uint32_t g_log_tail_addr;       /* 当前块在 Flash 里的地址 */
extern volatile uint32_t g_log_dump_cmds;       /* 收到的导出命令数（排障） */
extern volatile uint32_t g_log_dump_aborted;   /* 对端不收而中止的次数 */
extern volatile uint32_t g_log_dump_blocks;     /* 最近一次导出成功发出的块数 */
extern volatile uint32_t g_log_dump_hdr_bad;    /* 导出时块头无效的块数 */
extern volatile uint32_t g_log_dump_crc_bad;    /* 导出时数据 CRC 不过的块数 */
extern volatile uint32_t g_log_dump_scanned;    /* 导出时已检查的块数（进度） */
extern volatile uint32_t g_log_dump_chunks;     /* 已发出的切片数 */
extern volatile uint32_t g_log_ring_dropped;    /* 环缓冲满丢弃的字节数 */
extern volatile uint32_t g_log_high_water;      /* 环缓冲最高水位 */
extern volatile uint32_t g_log_block_count;     /* 配置的块数 */

#ifdef __cplusplus
}
#endif

#endif /* APP_LOG_STORE_H_ */
