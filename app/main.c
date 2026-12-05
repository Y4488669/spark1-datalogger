/**
  ******************************************************************************
  * @file    main.c
  * @brief   datalogger 主固件的入口
  *
  *          三传感器采样（200/10/1 Hz）+ 四页界面 + 配置持久化 + 频谱 +
  *          串口采集卡 + 板载 W25Q64 掉电安全日志。
  *
  *          **这个文件只有启动入口，没有任何一条初始化。** 顺序完全由注册决定：
  *          每个模块在自己文件末尾用 SYS_INIT() / DEVICE_DEFINE() 声明级别与
  *          优先级（见 docs/decisions/init-entry-sections.md）。改顺序就改那个
  *          数字，不要在这里加调用。
  *
  *             EARLY          FPU、RCC/GPIO 时钟                    board/board.c
  *             PRE_KERNEL_1   时钟 → OSInit() → 节拍 → 串口/GPIO/I²C  board/、app/os_glue.c
  *             PRE_KERNEL_2   SPI2、三颗传感器、显示屏               board/devices.c
  *             POST_KERNEL    （空，留给"设备就绪但还不能建任务"的条目）
  *             APPLICATION    Sampler_Init(10) → Ui_Init(20)        app/sampler.c、app/ui.c
  *                            → log_store_init(30) → proto_init(40) app/log_store.c、app/proto.c
  *             OSStart()
  ******************************************************************************
  */

#include "includes.h"

#include "core/init.h"

int main(void)
{
    /* 五级依次跑；每级内部再按 (优先级, 条目名) 排。
     * 失败只记账不中止——单个外设没初始化好不该让整机不启动。 */
    for (enum init_level lv = INIT_LEVEL_EARLY; lv < INIT_LEVEL_COUNT; lv++) {
        (void)sys_init_run_level(lv);
    }

    OSStart();                  /* 启动多任务调度，永不返回 */

    return 0;
}
