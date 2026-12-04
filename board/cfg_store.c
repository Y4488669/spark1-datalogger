/**
  ******************************************************************************
  * @file    cfg_store.c
  * @brief   配置持久化：Flash 扇区里的追加日志
  *
  *          记录格式（小端，长度按 4 字节对齐写，方便直接按字搬）：
  *            offset 0  magic  "S1CF"（0x46433153）
  *            offset 4  seq    递增序号，越大越新
  *            offset 8  len    用户数据长度
  *            offset 12 crc32  覆盖 seq、len 与用户数据
  *            offset 16 用户数据（最多 CFG_MAX_PAYLOAD 字节，向上对齐到 4）
  *
  *          加载：从扇区头顺序扫到第一个"不合法"的位置，取最后一条 CRC 正确的。
  *          保存：接在最后一条有效记录之后追加；剩余空间不够就擦除扇区再来。
  *
  *          Flash 访问必须按字对齐写（F4 支持字节编程，但按字写更省时间也更省事），
  *          所以用户数据先拷到对齐的临时缓冲，补齐后再逐字写入。
  ******************************************************************************
  */

#include "stm32f4xx_hal.h"

#include "board/cfg_store.h"

#define CFG_MAGIC        0x46433153u        /* "S1CF" */
#define CFG_HDR_SIZE     16u
#define CFG_ALIGN4(x)    (((x) + 3u) & ~3u)

volatile uint32_t g_cfg_scanned;
volatile uint32_t g_cfg_erases;
volatile uint32_t g_cfg_saves;
volatile int32_t  g_cfg_torn_seen;
volatile int32_t  g_cfg_last_status;

/* 写入用的对齐缓冲：头 + 最大用户数据 */
static uint32_t s_scratch[(CFG_HDR_SIZE + CFG_MAX_PAYLOAD) / 4u];

/* 保存游标：扇区扫一次就记住"下一条写哪里、序号该给几"。
 * 不做缓存的话每次保存都要把整个扇区扫一遍（128 KB），实测 600 次保存要跑 30 秒；
 * 有了游标就是常数时间。游标在擦除后重置。 */
static uint32_t s_cursor_addr;
static uint32_t s_cursor_seq;
static int      s_cursor_valid;

uint32_t Cfg_Crc32(const void *data, uint32_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFFu;

    for (uint32_t i = 0; i < len; i++) {
        crc ^= p[i];
        for (int b = 0; b < 8; b++) {
            crc = ((crc & 1u) != 0u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    return ~crc;
}

/* ---------------------------------------------------------------- 内部工具 */

static int flash_unlock(void)
{
    HAL_FLASH_Unlock();
    return CFG_OK;
}

static int flash_lock(void)
{
    HAL_FLASH_Lock();
    return CFG_OK;
}

/** @brief 擦除配置扇区（1~2 秒），完成后整块变成 0xFF */
static int cfg_erase_sector(void)
{
    FLASH_EraseInitTypeDef er = { 0 };
    uint32_t page_error = 0u;

    er.TypeErase    = FLASH_TYPEERASE_SECTORS;
    er.VoltageRange = FLASH_VOLTAGE_RANGE_3;    /* 2.7~3.6 V */
    er.Sector       = CFG_SECTOR_NUM;
    er.NbSectors    = 1u;

    if (HAL_FLASHEx_Erase(&er, &page_error) != HAL_OK) {
        return CFG_ERR_FLASH;
    }
    g_cfg_erases++;
    return CFG_OK;
}

/** @brief 从 addr 读一个 32 位字 */
static inline uint32_t cfg_read_word(uint32_t addr)
{
    return *(volatile const uint32_t *)addr;
}

/** @brief 取一条记录的字段 */
static void cfg_read_header(uint32_t addr, uint32_t *magic, uint32_t *seq,
                            uint32_t *len, uint32_t *crc)
{
    *magic = cfg_read_word(addr);
    *seq   = cfg_read_word(addr + 4u);
    *len   = cfg_read_word(addr + 8u);
    *crc   = cfg_read_word(addr + 12u);
}

/** @brief 校验一条记录的 CRC（用户数据在 addr + CFG_HDR_SIZE） */
static int cfg_crc_ok(uint32_t addr, uint32_t seq, uint32_t len)
{
    uint32_t crc = 0xFFFFFFFFu;

    /* 与 Cfg_Crc32 同算法，但分两段算：先 seq+len，再用户数据 */
    {
        uint8_t hdr[8];

        hdr[0] = (uint8_t)(seq); hdr[1] = (uint8_t)(seq >> 8);
        hdr[2] = (uint8_t)(seq >> 16); hdr[3] = (uint8_t)(seq >> 24);
        hdr[4] = (uint8_t)(len); hdr[5] = (uint8_t)(len >> 8);
        hdr[6] = (uint8_t)(len >> 16); hdr[7] = (uint8_t)(len >> 24);

        for (uint32_t i = 0; i < sizeof(hdr); i++) {
            crc ^= hdr[i];
            for (int b = 0; b < 8; b++) {
                crc = ((crc & 1u) != 0u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
            }
        }
    }

    for (uint32_t i = 0; i < len; i++) {
        uint32_t w = cfg_read_word(addr + CFG_HDR_SIZE + (i & ~3u));
        uint8_t byte = (uint8_t)(w >> ((i & 3u) * 8u));

        crc ^= byte;
        for (int b = 0; b < 8; b++) {
            crc = ((crc & 1u) != 0u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }

    return (crc ^ 0xFFFFFFFFu) == cfg_read_word(addr + 12u) ? 1 : 0;
}

/**
  * @brief 扫描扇区，找出最后一条有效记录
  * @param out_addr 最后一条有效记录的地址（没有则为 0）
  * @param out_seq  它的序号
  * @param out_end  它之后下一个可写的地址
  * @return 有效记录条数
  */
static uint32_t cfg_scan(uint32_t *out_addr, uint32_t *out_seq, uint32_t *out_end)
{
    uint32_t addr = CFG_SECTOR_ADDR;
    uint32_t count = 0u;
    uint32_t last_addr = 0u;
    uint32_t last_seq = 0u;
    uint32_t end = CFG_SECTOR_ADDR;
    int saw_torn = 0;

    while ((addr + CFG_HDR_SIZE) <= (CFG_SECTOR_ADDR + CFG_SECTOR_SIZE)) {
        uint32_t magic, seq, len, crc;

        cfg_read_header(addr, &magic, &seq, &len, &crc);
        if (magic != CFG_MAGIC) {
            break;                              /* 未写过的区域：0xFF */
        }
        if ((len > CFG_MAX_PAYLOAD) ||
            ((addr + CFG_HDR_SIZE + CFG_ALIGN4(len)) > (CFG_SECTOR_ADDR + CFG_SECTOR_SIZE))) {
            /* 头本身被写坏：这条以及后面都无法解析，让下次保存触发擦除重来。
             * 不能把 end 留在原地——那会让后面的每次保存都往同一个地址反复写，
             * Flash 无法二次编程，结果是"保存返回成功但什么都没写进去"。 */
            saw_torn = 1;
            end = CFG_SECTOR_ADDR + CFG_SECTOR_SIZE;
            break;
        }
        if (cfg_crc_ok(addr, seq, len) == 0) {
            /* 掉电写了半条：跳过它继续找，**写入位置要跟着推进** */
            saw_torn = 1;
            addr += CFG_HDR_SIZE + CFG_ALIGN4(len);
            end = addr;
            continue;
        }

        count++;
        last_addr = addr;
        last_seq = seq;
        end = addr + CFG_HDR_SIZE + CFG_ALIGN4(len);
        addr = end;
    }

    g_cfg_torn_seen = saw_torn;
    if (out_addr != NULL) { *out_addr = last_addr; }
    if (out_seq != NULL)  { *out_seq = last_seq; }
    if (out_end != NULL)  { *out_end = end; }
    return count;
}

/* ---------------------------------------------------------------- 对外接口 */

int Cfg_Init(void)
{
    /* 只做一次可读性检查：扇区头能读出来就认为地址配置正确 */
    (void)cfg_read_word(CFG_SECTOR_ADDR);
    return CFG_OK;
}

int Cfg_Load(void *out, uint32_t max_len, uint32_t *out_len)
{
    uint32_t addr = 0u, seq = 0u, end = 0u;
    uint32_t count;
    uint32_t len;

    if (out == NULL) {
        return CFG_ERR_PARAM;
    }

    count = cfg_scan(&addr, &seq, &end);
    g_cfg_scanned = count;
    s_cursor_addr = end;
    s_cursor_seq = seq;
    s_cursor_valid = 1;
    (void)seq;
    (void)end;

    if ((count == 0u) || (addr == 0u)) {
        g_cfg_last_status = CFG_ERR_EMPTY;
        return CFG_ERR_EMPTY;
    }

    len = cfg_read_word(addr + 8u);
    if (len > max_len) {
        g_cfg_last_status = CFG_ERR_PARAM;
        return CFG_ERR_PARAM;
    }

    for (uint32_t i = 0; i < len; i++) {
        uint32_t w = cfg_read_word(addr + CFG_HDR_SIZE + (i & ~3u));

        ((uint8_t *)out)[i] = (uint8_t)(w >> ((i & 3u) * 8u));
    }
    if (out_len != NULL) {
        *out_len = len;
    }
    g_cfg_last_status = CFG_OK;
    return CFG_OK;
}

int Cfg_Save(const void *data, uint32_t len)
{
    uint32_t addr = 0u, last_seq = 0u, end = CFG_SECTOR_ADDR;
    uint32_t need;
    uint32_t seq;
    int rc;

    if ((data == NULL) || (len == 0u) || (len > CFG_MAX_PAYLOAD)) {
        return CFG_ERR_PARAM;
    }

    if (s_cursor_valid == 0) {
        (void)cfg_scan(&addr, &last_seq, &end);
        s_cursor_addr = end;
        s_cursor_seq = last_seq;
        s_cursor_valid = 1;
    }
    (void)addr;
    end = s_cursor_addr;
    seq = s_cursor_seq + 1u;
    need = CFG_HDR_SIZE + CFG_ALIGN4(len);

    (void)flash_unlock();

    /* 空间不够就擦掉重来（代价 1~2 秒，所以追加策略很重要） */
    if ((end + need) > (CFG_SECTOR_ADDR + CFG_SECTOR_SIZE)) {
        rc = cfg_erase_sector();
        if (rc != CFG_OK) {
            (void)flash_lock();
            return rc;
        }
        end = CFG_SECTOR_ADDR;
        seq = 1u;
        s_cursor_addr = CFG_SECTOR_ADDR;
        s_cursor_seq = 0u;
    }

    /* 组装一条记录到对齐缓冲 */
    {
        uint8_t *p = (uint8_t *)s_scratch;
        uint32_t crc;

        for (uint32_t i = 0; i < sizeof(s_scratch); i++) {
            p[i] = 0u;
        }

        /* 先算 CRC：seq(4) + len(4) + 用户数据 */
        {
            uint8_t hdr[8];
            uint32_t hcrc = 0xFFFFFFFFu;

            hdr[0] = (uint8_t)(seq); hdr[1] = (uint8_t)(seq >> 8);
            hdr[2] = (uint8_t)(seq >> 16); hdr[3] = (uint8_t)(seq >> 24);
            hdr[4] = (uint8_t)(len); hdr[5] = (uint8_t)(len >> 8);
            hdr[6] = (uint8_t)(len >> 16); hdr[7] = (uint8_t)(len >> 24);

            for (uint32_t i = 0; i < sizeof(hdr); i++) {
                hcrc ^= hdr[i];
                for (int b = 0; b < 8; b++) {
                    hcrc = ((hcrc & 1u) != 0u) ? ((hcrc >> 1) ^ 0xEDB88320u) : (hcrc >> 1);
                }
            }
            for (uint32_t i = 0; i < len; i++) {
                hcrc ^= ((const uint8_t *)data)[i];
                for (int b = 0; b < 8; b++) {
                    hcrc = ((hcrc & 1u) != 0u) ? ((hcrc >> 1) ^ 0xEDB88320u) : (hcrc >> 1);
                }
            }
            crc = hcrc ^ 0xFFFFFFFFu;
        }

        s_scratch[0] = CFG_MAGIC;
        s_scratch[1] = seq;
        s_scratch[2] = len;
        s_scratch[3] = crc;
        for (uint32_t i = 0; i < len; i++) {
            p[CFG_HDR_SIZE + i] = ((const uint8_t *)data)[i];
        }
    }

    /* 逐字写入（F4 按字编程最快也最省事） */
    for (uint32_t i = 0; i < need; i += 4u) {
        uint32_t w = s_scratch[i / 4u];

        if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD, end + i, w) != HAL_OK) {
            (void)flash_lock();
            return CFG_ERR_FLASH;
        }
    }

    (void)flash_lock();

    /* 更新游标：下一条接在这条之后 */
    s_cursor_addr = end + need;
    s_cursor_seq = seq;
    s_cursor_valid = 1;

    g_cfg_saves++;
    g_cfg_last_status = CFG_OK;
    return CFG_OK;
}

int Cfg_Wipe(void)
{
    int rc;

    (void)flash_unlock();
    rc = cfg_erase_sector();
    (void)flash_lock();

    s_cursor_addr = CFG_SECTOR_ADDR;
    s_cursor_seq = 0u;
    s_cursor_valid = 1;
    return rc;
}
