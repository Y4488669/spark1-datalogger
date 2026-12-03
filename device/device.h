/**
  ******************************************************************************
  * @file    device.h
  * @brief   设备模型核心：设备对象、注册宏
  *
  *          设计参考 Zephyr 的 device 模型（zephyr/include/zephyr/device.h），
  *          取舍见 docs/decisions/device-framework.md 与
  *          docs/decisions/init-entry-sections.md。
  *
  *          和 Zephyr 的差异：
  *            1. 没有 devicetree，硬件实例写在 board/devices.c 的常量表里
  *            2. 没有 PM / deps / 延迟初始化 / 运行时增删设备
  *            3. 没有用户态，设备 API 就是普通函数指针
  *
  *          初始化顺序不在本文件里决定：DEVICE_DEFINE() 会额外生成一条 init entry，
  *          与 SYS_INIT() 一起由链接器按 (级别, 优先级) 排好，见 core/init.h。
  *          初始化引擎不认识本文件：它为每个设备生成一个包装函数接进引擎，
  *          所以依赖方向只有 device → core/init 这一条。
  ******************************************************************************
  */

#ifndef DEVICE_CORE_H_
#define DEVICE_CORE_H_

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#include "core/init.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------------------------------------------- 结构体 */

struct device;

/** 设备的可变状态，放 RAM。由 device_init() 写入 */
struct device_state {
    uint8_t initialized;    /* 1 = init 已成功执行 */
    uint8_t init_res;       /* init 返回值的正值；0 表示成功 */
};

/** 驱动提供的生命周期入口 */
struct device_ops {
    int (*init)(const struct device *dev);
};

/**
  * @brief 设备对象
  *
  * 约定：config 与 api 指向只读数据（ROM），state 与 data 指向可写数据（RAM）。
  * 多个实例共享同一份驱动代码，只有 data 是每实例一份。
  */
struct device {
    const char   *name;         /* 逻辑名，device_get_binding() 用它查找 */
    const void   *config;       /* 每实例的常量配置，驱动自己解释 */
    const void   *api;          /* 驱动的 API vtable，由子系统头文件定义类型 */
    struct device_state *state; /* 初始化状态，RAM */
    void         *data;         /* 每实例的可变数据，可为 NULL */
    struct device_ops ops;      /* 生命周期函数 */
};

/* ---------------------------------------------------------------- 注册宏 */

#define __DEV_STR_INNER(x) #x
#define __DEV_STR(x)       __DEV_STR_INNER(x)
#define __DEV_CONCAT_INNER(a, b) a##b
#define __DEV_CONCAT(a, b) __DEV_CONCAT_INNER(a, b)

/* 设备对象本身只按名字放进迭代段：顺序无所谓，查找与遍历用。
 * 初始化顺序由下面的 init entry 决定。 */
#define __DEVICE_OBJECT_SECTION(dev_id)                                         \
    __attribute__((section(".z_device_" __DEV_STR(dev_id))))

/**
  * @brief 定义一个设备
  * @param dev_id    C 标识符，也是段名的一部分，必须唯一
  * @param name_     逻辑名字符串，供 device_get_binding() 使用
  * @param init_fn   初始化函数，可为 NULL
  * @param data_     每实例可变数据的指针，可为 NULL
  * @param config_   每实例常量配置的指针，可为 NULL
  * @param level     初始化级别单词：EARLY / PRE_KERNEL_1 / PRE_KERNEL_2 /
  *                  POST_KERNEL / APPLICATION
  * @param prio      级别内的优先级，0..999 的整数常量（越小越早）
  * @param api_      API vtable 指针，可为 NULL
  *
  * 生成三样东西：设备对象（放 .z_device_<id>）、一个把 device_init() 包成
  * int (*)(void) 的包装函数、以及一条指向它的 init entry
  * （放 .z_init_<级别>_P_<优先级>_SUB_0_）。这样设备与 SYS_INIT 共用一套排序，
  * 而初始化引擎不需要知道 struct device 的存在。
  */
#define DEVICE_DEFINE(dev_id, name_, init_fn_, data_, config_, level, prio, api_) \
    static struct device_state dev_id##_state;                                  \
    const struct device dev_id __DEVICE_OBJECT_SECTION(dev_id) = {              \
        .name   = (name_),                                                      \
        .config = (config_),                                                    \
        .api    = (api_),                                                       \
        .state  = &dev_id##_state,                                              \
        .data   = (data_),                                                      \
        .ops    = { .init = (init_fn_) },                                       \
    };                                                                          \
    static int __DEV_CONCAT(__dev_init_, dev_id)(void)                          \
    {                                                                           \
        return device_init(&(dev_id));                                          \
    }                                                                           \
    INIT_ENTRY_DEFINE(__DEV_CONCAT(__init_dev_, dev_id),                        \
                      __DEV_CONCAT(__dev_init_, dev_id), level, prio, 0)

/** 在其他文件里声明一个设备，并在编译期取它的地址（不经过运行时查找） */
#define DEVICE_DECLARE(dev_id) extern const struct device dev_id;

/** 取设备指针，等价 Zephyr 的 DEVICE_DT_GET()：编译期解析，不是查找 */
#define DEVICE_GET(dev_id) (&(dev_id))

/* ---------------------------------------------------------------- 段边界 */
/* 由链接脚本提供：全部设备的一个连续数组，用于遍历与名字查找 */
extern const struct device __device_start[];
extern const struct device __device_end[];

/* ---------------------------------------------------------------- 接口 */

/**
  * @brief 初始化一个设备
  * @return 0 成功；-EALREADY 已经初始化过；失败时返回 init 的负错误码
  * @note  通常由 init entry 调用（即 sys_init_run_level()），
  *        也可以在运行时对未初始化的设备重试。
  */
int device_init(const struct device *dev);

/**
  * @brief 设备是否可用：init 被调用过且成功
  */
bool device_is_ready(const struct device *dev);

/**
  * @brief 按名字查找设备
  * @return 设备指针；名字不存在、名字为空，或设备尚未初始化成功时返回 NULL
  * @note  与 Zephyr 的 device_get_binding() 语义一致：只返回可用的设备。
  *        编译期已知的设备请直接用 DEVICE_GET()，不要走名字查找。
  */
const struct device *device_get_binding(const char *name);

/** 已注册的设备总数 */
size_t device_count(void);

#ifdef __cplusplus
}
#endif

#endif /* DEVICE_CORE_H_ */
