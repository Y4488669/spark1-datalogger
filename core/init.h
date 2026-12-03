/**
  ******************************************************************************
  * @file    init.h
  * @brief   初始化引擎：init entry、初始化级别、SYS_INIT()
  *
  *          这一层与"设备"无关：它只知道"有一条函数要在某个级别被调用"。
  *          设备怎么接进来由 device/device.h 负责（为每个设备生成一个包装函数）。
  *
  *          机制照搬 Zephyr 的 include/zephyr/init.h + kernel/init.c：
  *
  *            1. 每一条初始化在编译期生成一个 struct init_entry
  *            2. entry 被放进 .z_init_<级别>_P_<优先级>_SUB_<子优先级>_ 段
  *            3. 链接脚本按 (级别, 优先级) 排好，给出每一级的起止符号
  *            4. 启动时按级别逐段执行，顺序完全由链接顺序决定
  *
  *          与 Zephyr 的唯一差异：entry 里没有 dev 字段。Zephyr 需要它做 tracing、
  *          PM 和延迟初始化，本工程都没有；去掉之后 init 引擎不需要认识
  *          struct device，依赖方向只剩 device → init 一条。
  ******************************************************************************
  */

#ifndef CORE_INIT_H_
#define CORE_INIT_H_

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------------------------------------------- 初始化级别 */
/* 顺序号必须与链接脚本里输出段的排列顺序一致：EARLY → PRE_KERNEL_1 →
 * PRE_KERNEL_2 → POST_KERNEL → APPLICATION，最后是 __init_end。
 *
 * uC/OS-II 里这三段的含义：
 *   EARLY / PRE_KERNEL_1 / PRE_KERNEL_2 : OSInit() 之前，只能用寄存器与 HAL
 *   POST_KERNEL                         : OSInit() 之后，可以创建互斥量、信号量、任务
 *   APPLICATION                         : OSStart() 之前，可以用前面几级的成果 */
enum init_level {
    INIT_LEVEL_EARLY = 0,
    INIT_LEVEL_PRE_KERNEL_1,
    INIT_LEVEL_PRE_KERNEL_2,
    INIT_LEVEL_POST_KERNEL,
    INIT_LEVEL_APPLICATION,
    INIT_LEVEL_COUNT
};

/** 一条初始化记录。返回值非 0 记为失败，但不中断同级后续条目 */
struct init_entry {
    int (*init_fn)(void);
};

/* ---------------------------------------------------------------- 注册宏 */

#define __INIT_STR_INNER(x) #x
#define __INIT_STR(x)       __INIT_STR_INNER(x)
#define __INIT_CAT_INNER(a, b) a##b
#define __INIT_CAT(a, b) __INIT_CAT_INNER(a, b)

/* 段名：.z_init_<级别单词>_P_<优先级>_SUB_<子优先级>_<条目名>
 * 级别用单词（EARLY、PRE_KERNEL_1 …），链接脚本按每级的 _P_?_ / _P_??_ / _P_???_
 * 三组 glob 分别排序，让 1/2/3 位数的优先级也按数值排。
 *
 * 条目名必须进段名：否则同一 (级别, 优先级) 的所有条目段名完全相同，
 * 链接器对同名输入段保持"链接顺序"，顺序就变成由源文件顺序与链接顺序决定，
 * 与"优先级相同则按名字排序"的约定不符（i2c2/i2c3 曾经因此反序）。 */
#define __INIT_ENTRY_SECTION(level, prio, sub_prio, name)                       \
    __attribute__((section(".z_init_" __INIT_STR(level) "_P_" __INIT_STR(prio)  \
                           "_SUB_" __INIT_STR(sub_prio) "_" __INIT_STR(name))))

/**
  * @brief 定义一条 init entry（内部用，公开入口是 SYS_INIT 与 DEVICE_DEFINE）
  * @param entry   entry 的 C 标识符
  * @param fn_     函数指针，签名 int (*)(void)
  * @param level   级别单词：EARLY / PRE_KERNEL_1 / PRE_KERNEL_2 / POST_KERNEL / APPLICATION
  * @param prio    级别内优先级，0..999 的整数常量（越小越早）
  * @param sub     子优先级，通常写 0
  */
#define INIT_ENTRY_DEFINE(entry, fn_, level, prio, sub)                         \
    static const struct init_entry __attribute__((used))                        \
        __INIT_ENTRY_SECTION(level, prio, sub, entry) (entry) = {               \
            .init_fn = (fn_),                                                   \
        }

/**
  * @brief 注册一个初始化函数
  * @param init_fn  函数指针，签名 int (*)(void)，返回值非 0 记为失败
  * @param level    级别单词，不带 INIT_LEVEL_ 前缀
  * @param prio     级别内的优先级，0..999 的整数常量（越小越早）
  *
  * @note level 与 prio 必须是编译期常量，会参与段名拼接。
  */
#define SYS_INIT(init_fn, level, prio) SYS_INIT_NAMED(init_fn, init_fn, level, prio)

/** @brief 同上，用 name 区分同一函数的多次注册 */
#define SYS_INIT_NAMED(name, fn_, level, prio)                                  \
    INIT_ENTRY_DEFINE(__INIT_CAT(__init_, name), fn_, level, prio, 0)

/* ---------------------------------------------------------------- 段边界 */
/* 由链接脚本提供。每一级的 start 符号是下一级的分界，最后一级的末尾是 __init_end。 */
extern const struct init_entry __init_EARLY_start[];
extern const struct init_entry __init_PRE_KERNEL_1_start[];
extern const struct init_entry __init_PRE_KERNEL_2_start[];
extern const struct init_entry __init_POST_KERNEL_start[];
extern const struct init_entry __init_APPLICATION_start[];
extern const struct init_entry __init_end[];

/* ---------------------------------------------------------------- 接口 */

/**
  * @brief 执行某一级别的全部初始化
  * @param level INIT_LEVEL_xxx
  * @return 初始化失败的条数（0 表示全部成功）
  * @note  单条失败不会中断后续条目
  */
int sys_init_run_level(enum init_level level);

/** @brief 某一级别已注册的条目数（诊断用） */
size_t sys_init_count_level(enum init_level level);

#ifdef __cplusplus
}
#endif

#endif /* CORE_INIT_H_ */
