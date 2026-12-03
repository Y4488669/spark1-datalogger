/**
  ******************************************************************************
  * @file    init.c
  * @brief   按级别执行 init entry
  *
  *          照搬 Zephyr kernel/init.c 的 z_sys_init_run_level()：
  *          用一个指向各级起始符号的数组，第 level 级就是
  *          [levels[level], levels[level+1]) 这一段，顺序由链接脚本决定。
  *
  *          这里不认识任何具体模块——设备、板级、应用都只是"一条函数"。
  ******************************************************************************
  */

#include "core/init.h"

/* 顺序必须与 enum init_level 一致，最后一项是结束哨兵 */
static const struct init_entry *const s_levels[] = {
    __init_EARLY_start,
    __init_PRE_KERNEL_1_start,
    __init_PRE_KERNEL_2_start,
    __init_POST_KERNEL_start,
    __init_APPLICATION_start,
    __init_end,
};

int sys_init_run_level(enum init_level level)
{
    int failed = 0;

    if ((unsigned)level >= (unsigned)INIT_LEVEL_COUNT) {
        return 0;
    }

    for (const struct init_entry *entry = s_levels[level];
         entry < s_levels[level + 1]; entry++) {
        int rc;

        if (entry->init_fn == NULL) {
            continue;
        }

        rc = entry->init_fn();
        if (rc != 0) {
            failed++;               /* 一条失败不中断后续条目（DEV-02.4） */
        }
    }

    return failed;
}

size_t sys_init_count_level(enum init_level level)
{
    if ((unsigned)level >= (unsigned)INIT_LEVEL_COUNT) {
        return 0u;
    }
    return (size_t)(s_levels[level + 1] - s_levels[level]);
}
