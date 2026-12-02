/**
  ******************************************************************************
  * @file    device.c
  * @brief   设备模型核心：按级别初始化、就绪判断、按名字查找
  *
  *          这里没有注册表，只有一个连续数组：链接脚本把 .z_device_* 段按
  *          (级别, 优先级) 排好后给出的 [__device_start, __device_end) 区间。
  ******************************************************************************
  */

#include <string.h>

#include "device/device.h"

/** 取某个级别的设备区间；级别非法时返回两个 NULL */
static void device_level_range(uint8_t level, const struct device **first,
                               const struct device **last)
{
    switch (level) {
    case DEVICE_LEVEL_PRE_KERNEL:
        *first = __device_level1_start;
        *last  = __device_level1_end;
        break;
    case DEVICE_LEVEL_POST_KERNEL:
        *first = __device_level2_start;
        *last  = __device_level2_end;
        break;
    case DEVICE_LEVEL_APPLICATION:
        *first = __device_level3_start;
        *last  = __device_level3_end;
        break;
    default:
        *first = NULL;
        *last  = NULL;
        break;
    }
}

/**
  * @brief 初始化一个设备（内部函数）
  * @note  init 只执行一次：已经成功的不重复执行（DEV-02.3）。
  *        返回值取正值存进 state.init_res，与 Zephyr 的 do_device_init() 一致。
  */
static int device_init_one(const struct device *dev)
{
    int rc = 0;

    if (dev->state->initialized) {
        return 0;
    }

    if (dev->ops.init != NULL) {
        rc = dev->ops.init(dev);
        if (rc < 0) {
            rc = -rc;                       /* 存正值，取用时再取负 */
        }
        dev->state->init_res = (uint8_t)((rc > 0xFF) ? 0xFF : rc);
    }

    if (rc == 0) {
        dev->state->initialized = 1u;
    }

    return -rc;
}

int device_init_level(uint8_t level)
{
    const struct device *first;
    const struct device *last;
    int failed = 0;

    device_level_range(level, &first, &last);
    if (first == NULL) {
        return 0;
    }

    for (const struct device *dev = first; dev < last; dev++) {
        if (device_init_one(dev) != 0) {
            failed++;                       /* 一个设备失败不影响后续设备（DEV-02.4） */
        }
    }

    return failed;
}

bool device_is_ready(const struct device *dev)
{
    if (dev == NULL || dev->state == NULL) {
        return false;
    }
    return dev->state->initialized != 0u;
}

const struct device *device_get_binding(const char *name)
{
    if (name == NULL) {
        return NULL;
    }

    for (const struct device *dev = __device_start; dev < __device_end; dev++) {
        if (dev->name != NULL && strcmp(dev->name, name) == 0) {
            return dev;
        }
    }

    return NULL;
}

size_t device_count(void)
{
    return (size_t)(__device_end - __device_start);
}
