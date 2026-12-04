/**
  ******************************************************************************
  * @file    cfg_store.h
  * @brief   配置持久化：内部 Flash 末尾扇区的追加日志
  *
  *          为什么用追加日志而不是"写两个备份槽"：
  *            F4 的最小擦除单位是 16 KB（扇区 0-3）或 128 KB（扇区 4-11），
  *            一次保存就擦一个扇区既慢又磨损。改成在扇区里**顺序追加**：
  *            每条记录带序号与 CRC32，读的时候取最后一条 CRC 正确的；
  *            只有写满整个扇区才擦除重来。掉电时最后一条写坏的记录被 CRC 拒绝，
  *            前一条仍然有效——这就是掉电安全的来源。
  *
  *          ⚠️ 擦除 128 KB 扇区在本板实测约 1~2 秒，写一条记录约 3 ms。
  *             这两种操作都会让 CPU 停住（Flash 忙时取指被挂起），
  *             所以**不要在采样任务里调用**，只在用户改设置之后保存。
  ******************************************************************************
  */

#ifndef BOARD_CFG_STORE_H_
#define BOARD_CFG_STORE_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** 配置扇区：STM32F407ZG 1 MB Flash 的最后 128 KB（扇区 11） */
#define CFG_SECTOR_ADDR     0x080E0000UL
#define CFG_SECTOR_SIZE     (128u * 1024u)
#define CFG_SECTOR_NUM      11u

/** 单条记录能装的最大字节数（含头尾开销之外的用户数据） */
#define CFG_MAX_PAYLOAD     256u

/** 状态码 */
#define CFG_OK              0
#define CFG_ERR_EMPTY       (-1)    /* 没有任何有效记录 */
#define CFG_ERR_PARAM       (-2)
#define CFG_ERR_FLASH       (-3)

/* ---------------------------------------------- 供 tools/verify-cfg.sh 读 */
extern volatile uint32_t g_cfg_scanned;     /* 最近一次加载扫描到的记录数 */
extern volatile uint32_t g_cfg_erases;      /* 累计擦除次数 */
extern volatile uint32_t g_cfg_saves;       /* 累计保存次数 */
extern volatile int32_t  g_cfg_torn_seen;   /* 最近一次加载是否跳过坏记录（1 = 有） */
extern volatile int32_t  g_cfg_last_status; /* 最近一次加载的返回码 */

/** @brief 初始化（只做地址校验，不擦不写） */
int Cfg_Init(void);

/**
  * @brief 读最后一条有效记录
  * @param out     输出缓冲区
  * @param max_len out 的容量
  * @param out_len 实际读到的长度（可为 NULL）
  * @return CFG_OK / CFG_ERR_EMPTY / CFG_ERR_PARAM
  */
int Cfg_Load(void *out, uint32_t max_len, uint32_t *out_len);

/**
  * @brief 追加一条记录
  * @note  写满时自动擦除扇区再写。**会阻塞 1~2 秒**（仅在擦除时）。
  */
int Cfg_Save(const void *data, uint32_t len);

/**
  * @brief 只擦除、不写（自检与恢复用）
  */
int Cfg_Wipe(void);

/** @brief CRC32（IEEE 802.3，逐位实现，不占查找表空间） */
uint32_t Cfg_Crc32(const void *data, uint32_t len);

#ifdef __cplusplus
}
#endif

#endif /* BOARD_CFG_STORE_H_ */
