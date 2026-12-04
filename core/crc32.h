/**
  ******************************************************************************
  * @file    crc32.h
  * @brief   CRC32（IEEE 802.3），逐位实现，不占查找表空间
  *
  *          配置存储与采集卡的帧校验都用它，所以放在 core/ 而不是某一个模块里。
  ******************************************************************************
  */

#ifndef CORE_CRC32_H_
#define CORE_CRC32_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 计算 data[0..len) 的 CRC32 */
uint32_t Crc32(const void *data, uint32_t len);

/** @brief 增量计算：先传初值 0xFFFFFFFF，最后自行取反 */
uint32_t Crc32_Update(uint32_t crc, const void *data, uint32_t len);

#ifdef __cplusplus
}
#endif

#endif /* CORE_CRC32_H_ */
