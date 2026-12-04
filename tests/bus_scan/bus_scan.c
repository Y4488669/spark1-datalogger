/**
  ******************************************************************************
  * @file    bus_scan.c
  * @brief   总线与串口自检固件（独立目标）
  *
  *          上板后从 ST-Link 虚拟串口（115200 8N1）打印两条软 I²C 总线上
  *          应答的设备地址，同时把结果写进 RAM 全局变量供 tools/verify-bus.sh 读取。
  *
  *          预期（星火一号）：
  *            I2C2 (PF1/PF0) : 0x1E (AP3216C)、0x68 (ICM-20608)
  *            I2C3 (PE0/PE1) : 0x38 (AHT21)
  *
  *          构建、烧写、查看：
  *            cmake --build build/Debug --target bus_scan
  *            STM32_Programmer_CLI -c port=SWD -w build/Debug/bus_scan.hex -v -rst
  *            tio /dev/ttyACM0 -b 115200      # 先开串口再复位板子
  *            ./tools/verify-bus.sh build/Debug/bus_scan.elf
  ******************************************************************************
  */

#include <string.h>

#include "board/board.h"
#include "board/devices.h"
#include "board/uart.h"
#include "core/init.h"
#include "device/device.h"
#include "device/i2c/i2c.h"

/* 结果放在 RAM，调试器可读 */
volatile uint32_t g_bus_scan_done;
volatile uint32_t g_i2c2_count;
volatile uint32_t g_i2c3_count;
volatile uint32_t g_i2c2_addrs[8];
volatile uint32_t g_i2c3_addrs[8];
volatile uint32_t g_bus_scan_ok;

static void print_addrs(const char *tag, const uint8_t *addrs, size_t n)
{
    (void)Log_Printf("%s: %u device(s)", tag, (unsigned)n);
    for (size_t i = 0u; i < n; i++) {
        (void)Log_Printf(" 0x%02x", addrs[i]);
    }
    (void)Log_Printf("\r\n");
}

static int bus_scan(void)
{
    uint8_t found2[8];
    uint8_t found3[8];
    size_t n2;
    size_t n3;

    (void)Log_Printf("\r\n=== spark1 bus scan ===\r\n");

    /* 设备框架在 Board_Init() 里已经跑完 EARLY..PRE_KERNEL_2，
     * 端口与两条 I²C 总线都已初始化。先报告设备状态。 */
    (void)Log_Printf("dev_i2c2 ready=%u  dev_i2c3 ready=%u\r\n",
                     (unsigned)device_is_ready(DEVICE_GET(dev_i2c2)),
                     (unsigned)device_is_ready(DEVICE_GET(dev_i2c3)));

    n2 = i2c_scan(DEVICE_GET(dev_i2c2), found2, sizeof(found2));
    n3 = i2c_scan(DEVICE_GET(dev_i2c3), found3, sizeof(found3));

    print_addrs("I2C2 (PF1/PF0)", found2, n2);
    print_addrs("I2C3 (PE0/PE1)", found3, n3);

    g_i2c2_count = (uint32_t)n2;
    g_i2c3_count = (uint32_t)n3;
    for (size_t i = 0u; i < n2 && i < 8u; i++) {
        g_i2c2_addrs[i] = found2[i];
    }
    for (size_t i = 0u; i < n3 && i < 8u; i++) {
        g_i2c3_addrs[i] = found3[i];
    }

    /* 是否扫描到预期的三颗器件 */
    uint32_t ok = 0u;
    for (size_t i = 0u; i < n2; i++) {
        if (found2[i] == 0x1eu) { ok |= 1u << 0; }
        if (found2[i] == 0x68u) { ok |= 1u << 1; }
    }
    for (size_t i = 0u; i < n3; i++) {
        if (found3[i] == 0x38u) { ok |= 1u << 2; }
    }
    g_bus_scan_ok = (ok == 0x7u) ? 1u : 0u;
    g_bus_scan_done = 1u;

    (void)Log_Printf("expect 0x1e+0x68 on I2C2, 0x38 on I2C3 -> %s\r\n",
                     (g_bus_scan_ok != 0u) ? "PASS" : "FAIL");
    return 0;
}

/* 板级初始化会启动 SysTick（给 uC/OS-II 用）。本固件不跑 OS，
 * 这里只喂 HAL 的毫秒计数器，好让 HAL_Delay() 可用。 */
void SysTick_Handler(void)
{
    HAL_IncTick();
}

int main(void)
{
    Board_Init();               /* EARLY..PRE_KERNEL_2：时钟、节拍、串口、端口、I2C */

    /* 每秒重扫一次：USB CDC 没有流控，主机没打开串口时先发的字节会丢，
     * 周期打印就不需要抢时机了。 */
    for (;;) {
        (void)bus_scan();
        HAL_Delay(1000u);
    }
}
