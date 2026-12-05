#
# 星火一号 (STM32F407ZGTx) + uC/OS-II + LED 例程
#
# 构建：
#   cmake -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/arm-none-eabi.cmake
#   cmake --build build
#
# 产物：
#   build/spark1_ucos_ii_led.elf / .hex / .bin
#
# 烧写（板载 ST-Link，需装 STM32CubeProgrammer）：
#   cmake --build build --target flash
#

cmake_minimum_required(VERSION 3.20)

project(spark1_datalogger
        VERSION 2.0.0
        DESCRIPTION "Spark-1 三传感器数据记录仪（uC/OS-II + STM32F407ZG）"
        LANGUAGES C ASM)

if(NOT CMAKE_TOOLCHAIN_FILE)
    message(FATAL_ERROR
        "请使用交叉编译工具链文件:\n"
        "  cmake -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/arm-none-eabi.cmake")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ------------------------------------------------------------------ 全局选项
set(MCU_DEFINES
    STM32F407xx            # 器件型号（HAL/CMSIS 靠它选头文件）
    USE_HAL_DRIVER         # 使用 HAL 而不是标准外设库
)

# ------------------------------------------------------------------ 编译优化
# 没指定 CMAKE_BUILD_TYPE 时默认 Release（-O2）
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

set(CMAKE_C_FLAGS_DEBUG   "-Og -g3")
set(CMAKE_C_FLAGS_RELEASE "-O2 -g")

# ------------------------------------------------------------------ 头文件路径
set(INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}          # 让 device/ 里的头文件用 "device/xxx.h" 限定路径引用
    ${CMAKE_SOURCE_DIR}/app
    ${CMAKE_SOURCE_DIR}/board
    ${CMAKE_SOURCE_DIR}/uCOS-II/Source
    ${CMAKE_SOURCE_DIR}/uCOS-II/Ports
    ${CMAKE_SOURCE_DIR}/vendor/stm32/CMSIS/Include
    ${CMAKE_SOURCE_DIR}/vendor/stm32/CMSIS/Device/Include
    ${CMAKE_SOURCE_DIR}/vendor/stm32/STM32F4xx_HAL_Driver/Inc
)

# ------------------------------------------------------------------ 源文件
# 主固件专属：入口与 LED/按键任务
# 主固件（datalogger）的应用层。LED/按键演示已移到 tests/led_demo，不再属于主固件。
set(APP_SOURCES
    app/main.c
    app/ui.c                            # 四页界面 + 按键
    app/os_glue.c                       # Delay_Ms 的内核后端（强符号）
    app/sampler.c                       # 三个采样任务 + 样本输出任务
    app/fft.c                           # 1024 点 FFT（采样任务往里喂样本）
    app/fastmath.c                      # 自带 sinf/cosf/sqrtf，不依赖 libm
    app/proto.c                         # 采集卡帧协议（USART1 → PC）
    app/log_store.c                     # W25Q64 上的掉电安全追加日志
)

# 所有固件共用：中断向量处理、板级启动（Board_Init + SYS_INIT 注册）、时钟、按键
# 裸机自检固件（bus_scan/bringup）不需要 uC/OS-II 的中断处理
set(IT_SOURCES
    app/stm32f4xx_it.c
)

set(COMMON_SOURCES
    board/board.c
    board/clock.c
    board/delay.c
    board/dwt.c
    board/cfg_store.c
    board/key.c
    board/lcd.c
    board/uart.c
)

# 基础设施：初始化引擎（与设备无关）
set(CORE_SOURCES
    core/init.c                         # init entry 排序与分级执行
    core/crc32.c                        # CRC32（配置存储与采集卡共用）
)

# 设备框架：核心 + 两个子系统（gpio / led），与具体板子无关
set(DEVICE_SOURCES
    device/device.c                     # 框架核心
    device/gpio/gpio_stm32.c            # gpio 子系统的 STM32F4 驱动
    device/led/led_gpio.c               # led 子系统（建在 gpio 之上）
    device/i2c/i2c.c                    # i2c 子系统通用事务（reg 读写、scan）
    device/i2c/i2c_gpio.c               # 软 I²C 驱动
    device/sensor/sensor.c              # sensor 子系统（v1）单位换算
    device/sensor/icm20608.c            # ICM-20608 六轴 IMU 驱动
    device/sensor/ap3216c.c             # AP3216C 光照/红外/接近驱动
    device/sensor/aht21.c               # AHT21 温湿度驱动
    device/display/st7789v.c            # ST7789V3 显示屏驱动
    device/display/gfx.c                # 条带画布 + 5×7 字体
    device/spi/spi_stm32.c              # spi 子系统的 STM32F4 驱动
    device/flash/w25q.c                 # W25Q64（8 MB SPI NOR）驱动
)

# 板级：实例表（相当于 Zephyr 的 devicetree），与 device/ 的驱动分开
set(BOARD_SOURCES
    board/devices.c
)

# uC/OS-II 内核（ucos_ii.c 是把所有 .c 合并的版本，不能和下面的一起编译）
set(UCOS_SOURCES
    uCOS-II/Source/os_core.c
    uCOS-II/Source/os_flag.c
    uCOS-II/Source/os_mbox.c
    uCOS-II/Source/os_mem.c
    uCOS-II/Source/os_mutex.c
    uCOS-II/Source/os_q.c
    uCOS-II/Source/os_sem.c
    uCOS-II/Source/os_task.c
    uCOS-II/Source/os_time.c
    uCOS-II/Source/os_tmr.c
    # 移植层
    uCOS-II/Ports/os_cpu_c.c
    uCOS-II/Ports/os_dbg.c
    uCOS-II/Ports/os_cpu_a.S     # GCC 语法版（原 Keil .asm 已转换）
)

# 启动文件 + CMSIS + HAL
set(DRIVER_SOURCES
    vendor/stm32/CMSIS/Device/Source/startup_stm32f407xx.s
    vendor/stm32/CMSIS/Device/Source/system_stm32f4xx.c
    vendor/stm32/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal.c
    vendor/stm32/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_cortex.c
    vendor/stm32/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_rcc.c
    vendor/stm32/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_rcc_ex.c
    vendor/stm32/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_gpio.c
    vendor/stm32/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_pwr.c
    vendor/stm32/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_pwr_ex.c
    vendor/stm32/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_flash.c
    vendor/stm32/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_flash_ex.c
    vendor/stm32/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_dma.c
    vendor/stm32/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_dma_ex.c
    vendor/stm32/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_exti.c
    vendor/stm32/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_uart.c
    vendor/stm32/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_sram.c    # FSMC：LCD 的 8080 并口
    vendor/stm32/STM32F4xx_HAL_Driver/Src/stm32f4xx_ll_fsmc.c
    vendor/stm32/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_spi.c
)

# ------------------------------------------------------------------ 可执行文件
add_executable(${PROJECT_NAME}
    ${APP_SOURCES}
    ${COMMON_SOURCES}
    ${IT_SOURCES}
    ${CORE_SOURCES}
    ${DEVICE_SOURCES}
    ${BOARD_SOURCES}
    ${UCOS_SOURCES}
    ${DRIVER_SOURCES}
)

target_include_directories(${PROJECT_NAME} PRIVATE ${INCLUDE_DIRS})
target_compile_definitions(${PROJECT_NAME} PRIVATE ${MCU_DEFINES})
target_compile_options(${PROJECT_NAME} PRIVATE
    -Wall
    -Wextra
    # 注意：没有开 -Wundef。它本来能挡住"`#if 某宏` 里宏没 include 到、静默取 0"
    # （2026-12-05 栽过一次：proto.c 看不到 app_cfg.h，PROTO_ENABLE_AT_BOOT
    # 恒为 0，采集卡开机干脆没打开），但 vendor 的 HAL 头里有几百处未定义的
    # USE_HAL_xxx_REGISTER_CALLBACKS，开了会淹掉真正有用的告警。
    -Wno-unused-parameter
    -ffunction-sections
    -fdata-sections
    -fno-common
)

set(LINKER_SCRIPT ${CMAKE_SOURCE_DIR}/STM32F407ZGTx_FLASH.ld)

target_link_options(${PROJECT_NAME} PRIVATE
    -T${LINKER_SCRIPT}
    --specs=nano.specs        # newlib-nano，省 flash
    --specs=nosys.specs       # 没有 OS 系统调用，用桩函数
    -Wl,--gc-sections
    -Wl,-Map=${PROJECT_NAME}.map
    -Wl,--print-memory-usage
    -Wl,--no-warn-rwx-segments
)

set_target_properties(${PROJECT_NAME} PROPERTIES
    OUTPUT_NAME "spark1_datalogger"
    SUFFIX ".elf"
    LINK_DEPENDS ${LINKER_SCRIPT}
)

# ------------------------------------------------------------------ 生成 hex / bin
# 必须挂成 POST_BUILD：写成独立的 custom_target 就不在默认构建图里，
# `cmake --build --preset Debug` 只更新 .elf，而 .hex 保持上一次的样子——
# 于是"编译成功、烧写成功"，但烧进去的是旧固件（2026-12-05 实际踩过：
# 改了采样输出任务却怎么验证都不对，因为 hex 是前一天的）。
set(HEX_FILE "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.hex")
set(BIN_FILE "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.bin")

add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O ihex   $<TARGET_FILE:${PROJECT_NAME}> "${HEX_FILE}"
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${PROJECT_NAME}> "${BIN_FILE}"
    BYPRODUCTS "${HEX_FILE}" "${BIN_FILE}"
    COMMENT "生成 ${PROJECT_NAME}.hex / .bin"
    VERBATIM
)
# ------------------------------------------------------------------ 烧写 / 调试（ST-Link）
# STM32CubeProgrammer CLI（ST-Link）
find_program(STM32_PROGRAMMER_CLI
    NAMES STM32_Programmer_CLI
    HINTS /opt/st/stm32cubeclt_*/STM32CubeProgrammer/bin
          "/opt/STMicroelectronics/STM32Cube/STM32CubeProgrammer/bin"
          "$ENV{HOME}/STMicroelectronics/STM32Cube/STM32CubeProgrammer/bin"
)

if(STM32_PROGRAMMER_CLI)
    # ── 主固件 ──
    # 普通连接烧写（板子正常运行状态）
    add_custom_target(flash
        COMMAND ${STM32_PROGRAMMER_CLI} -c port=SWD -w ${HEX_FILE} -v -rst
        DEPENDS ${PROJECT_NAME}
        COMMENT "用 ST-Link 烧写主固件（STM32_Programmer_CLI）"
        VERBATIM
    )
    # connect-under-reset：程序跑飞 / 进了低功耗 / SWD 连不上时用这个
    add_custom_target(flash-ur
        COMMAND ${STM32_PROGRAMMER_CLI} -c port=SWD mode=UR -w ${HEX_FILE} -v -rst
        DEPENDS ${PROJECT_NAME}
        COMMENT "用 ST-Link 在复位状态下烧写（connect under reset）"
        VERBATIM
    )

    # 只读芯片信息，用来确认 SWD 通不通
    add_custom_target(probe
        COMMAND ${STM32_PROGRAMMER_CLI} -c port=SWD
        COMMENT "读取目标芯片信息"
        VERBATIM
    )
    message(STATUS "烧写目标 flash / flash-ur / probe 可用: ${STM32_PROGRAMMER_CLI}")
else()
    message(STATUS "未找到 STM32_Programmer_CLI，flash 目标不可用（可直接烧 .hex/.bin）")
endif()

# OpenOCD 方式（如果装了 openocd）
find_program(OPENOCD_BIN NAMES openocd)
if(OPENOCD_BIN)
    add_custom_target(flash-openocd
        COMMAND ${OPENOCD_BIN} -f interface/stlink.cfg -f target/stm32f4x.cfg
                -c "program $<TARGET_FILE:${PROJECT_NAME}> verify reset exit"
        DEPENDS ${PROJECT_NAME}
        COMMENT "用 OpenOCD 烧写"
    )
endif()
