/**
  ******************************************************************************
  * @file    crc32.c
  * @brief   CRC32（IEEE 802.3）实现
  ******************************************************************************
  */

#include "core/crc32.h"

uint32_t Crc32_Update(uint32_t crc, const void *data, uint32_t len)
{
    const uint8_t *p = (const uint8_t *)data;

    for (uint32_t i = 0; i < len; i++) {
        crc ^= p[i];
        for (int b = 0; b < 8; b++) {
            crc = ((crc & 1u) != 0u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    return crc;
}

uint32_t Crc32(const void *data, uint32_t len)
{
    return Crc32_Update(0xFFFFFFFFu, data, len) ^ 0xFFFFFFFFu;
}
