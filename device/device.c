/**
  ******************************************************************************
  * @file    device.c
  * @brief   设备模型核心：设备初始化、就绪判断、按名字查找
  *
  *          这里没有注册表，只有一个连续数组：链接脚本把 .z_device_* 段排好后
  *          给出的 [__device_start, __device_end) 区间。
  *          初始化顺序不在这里决定，见 device/init.c。
  ******************************************************************************
  */

#include <errno.h>
#include <string.h>

#include "device/device.h"

int device_init(const struct device *dev)
{
    int rc = 0;

    if (dev == NULL || dev->state == NULL) {
        return -EINVAL;
    }
    if (dev->state->initialized) {
        return -EALREADY;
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

bool device_is_ready(const struct device *dev)
{
    if (dev == NULL || dev->state == NULL) {
        return false;
    }
    return dev->state->initialized != 0u;
}

const struct device *device_get_binding(const char *name)
{
    /* 空名字匹配不到任何设备，直接返回，语义与 Zephyr 一致 */
    if (name == NULL || name[0] == '\0') {
        return NULL;
    }

    for (const struct device *dev = __device_start; dev < __device_end; dev++) {
        if (dev->name == NULL) {
            continue;
        }
        if (dev->name == name || strcmp(dev->name, name) == 0) {
            /* 只返回可用的设备：初始化失败或还没初始化的一律当作没有 */
            return device_is_ready(dev) ? dev : NULL;
        }
    }

    return NULL;
}

size_t device_count(void)
{
    return (size_t)(__device_end - __device_start);
}
