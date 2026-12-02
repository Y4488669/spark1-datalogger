/**
  ******************************************************************************
  * @file    device.h
  * @brief   设备模型核心：设备对象、注册宏、初始化分级
  *
  *          设计参考 Zephyr 的 device 模型（zephyr/include/zephyr/device.h），
  *          取舍见 docs/decisions/device-framework.md。
  *
  *          和 Zephyr 的差异：
  *            1. 没有 devicetree，硬件实例写在 device/devices.c 的常量表里
  *            2. 设备和 init entry 合成一个段（.z_device_*），按 (级别, 优先级) 排序
  *            3. 没有 PM / deps / 延迟初始化 / 运行时增删设备
  ******************************************************************************
  */

#ifndef DEVICE_CORE_H_
#define DEVICE_CORE_H_

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------------------------------------------- 初始化级别 */
/* 数字即排序键，必须是不带后缀的整数常量。
 * 级别与 uC/OS-II 的启动顺序对应：
 *   PRE_KERNEL  : 在 OSInit() 之前跑，只能用寄存器与 HAL，不能创建内核对象
 *   POST_KERNEL : 在 OSInit() 之后跑，可以用互斥量、信号量、任务
 *   APPLICATION : 在 OSStart() 之前跑，用于依赖前两级设备的初始化 */
#define DEVICE_LEVEL_PRE_KERNEL      1
#define DEVICE_LEVEL_POST_KERNEL     2
#define DEVICE_LEVEL_APPLICATION     3

/* ---------------------------------------------------------------- 结构体 */

struct device;

/** 设备的可变状态，放 RAM。Zephyr 里由内核写入，这里由 device_init_level() 写入 */
struct device_state {
    uint8_t initialized;    /* 1 = init 已成功执行 */
    uint8_t init_res;       /* init 返回值的正值；0 表示成功 */
};

/** 驱动提供的初始化入口 */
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

#define __DEVICE_STR_INNER(x) #x
#define __DEVICE_STR(x)       __DEVICE_STR_INNER(x)

/* 段名：.z_device_<级别>_P_<优先级>_<设备名>
 * 链接脚本按 ".z_device_<级别>_P_?_*"、"_P_??_*"、"_P_???_*" 三组分别排序，
 * 让 1/2/3 位数的优先级也能按数值排。级别写单词前缀，保证级别优先于优先级。
 * level 与 prio 必须是整数常量字面量，不能带 u 后缀。 */
#define __DEVICE_SECTION(level, prio, dev_id)                                  \
    __attribute__((section(".z_device_" __DEVICE_STR(level) "_P_"              \
                           __DEVICE_STR(prio) "_" __DEVICE_STR(dev_id))))

/**
  * @brief 定义一个设备
  * @param dev_id    C 标识符，也是段名的一部分，必须唯一
  * @param name_     逻辑名字符串，供 device_get_binding() 使用
  * @param init_fn   初始化函数，可为 NULL
  * @param data_     每实例可变数据的指针，可为 NULL
  * @param config_   每实例常量配置的指针，可为 NULL
  * @param level     初始化级别，DEVICE_LEVEL_xxx，整数常量
  * @param prio      级别内的优先级，越大越晚，0..999 的整数常量
  * @param api_      API vtable 指针，可为 NULL
  *
  * 设备对象与它的 state 都用 dev_id 派生的名字，所以同一文件内可用多次。
  */
#define DEVICE_DEFINE(dev_id, name_, init_fn, data_, config_, level, prio, api_) \
    static struct device_state dev_id##_state;                                  \
    const struct device dev_id __DEVICE_SECTION(level, prio, dev_id) = {        \
        .name  = (name_),                                                       \
        .config = (config_),                                                    \
        .api   = (api_),                                                        \
        .state = &dev_id##_state,                                               \
        .data  = (data_),                                                       \
        .ops   = { .init = (init_fn) },                                         \
    }

/** 在其他文件里声明一个设备，并在编译期取它的地址（不经过运行时查找） */
#define DEVICE_DECLARE(dev_id) extern const struct device dev_id;

/** 取设备指针，等价 Zephyr 的 DEVICE_DT_GET()：编译期解析，不是查找 */
#define DEVICE_GET(dev_id) (&(dev_id))

/* ---------------------------------------------------------------- 段边界 */
/* 由链接脚本提供。遍历全部设备用 __device_start/__device_end；
 * 初始化某一级别用 __device_levelN_start/end（N = 1..3）。 */
extern const struct device __device_start[];
extern const struct device __device_end[];

extern const struct device __device_level1_start[];
extern const struct device __device_level1_end[];
extern const struct device __device_level2_start[];
extern const struct device __device_level2_end[];
extern const struct device __device_level3_start[];
extern const struct device __device_level3_end[];

/* ---------------------------------------------------------------- 接口 */

/**
  * @brief 初始化某一级别的全部设备
  * @param level DEVICE_LEVEL_PRE_KERNEL / POST_KERNEL / APPLICATION
  * @return 该级别内初始化失败的设备数（0 表示全部成功）
  * @note  单个设备失败不会中断后续设备；失败原因存在各设备的 state.init_res 里
  */
int device_init_level(uint8_t level);

/**
  * @brief 设备是否可用：init 被调用过且成功
  */
bool device_is_ready(const struct device *dev);

/**
  * @brief 按名字查找设备
  * @return 设备指针，找不到返回 NULL
  */
const struct device *device_get_binding(const char *name);

/** 已注册的设备总数 */
size_t device_count(void);

#ifdef __cplusplus
}
#endif

#endif /* DEVICE_CORE_H_ */
