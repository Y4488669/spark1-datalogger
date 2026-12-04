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

project(spark1_ucos_ii_led
        VERSION 1.0.0
        DESCRIPTION "uC/OS-II LED demo ported to Spark-1 (STM32F407ZG)"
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
set(APP_SOURCES
    app/main.c
    app/app.c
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
    OUTPUT_NAME "spark1_ucos_ii_led"
    SUFFIX ".elf"
    LINK_DEPENDS ${LINKER_SCRIPT}
)

# ------------------------------------------------------------------ datalogger 应用
# 与主固件共用板级/设备/内核，应用层换成采样任务 + 三页界面。
#   cmake --build build/Debug --target spark1_datalogger
add_executable(spark1_datalogger
    app/datalogger_main.c
    app/os_glue.c
    app/sampler.c
    app/ui.c
    app/proto.c
    app/log_store.c
    app/fft.c                           # 频谱页与采样任务都要用
    app/fastmath.c
    ${COMMON_SOURCES}
    ${IT_SOURCES}
    ${CORE_SOURCES}
    ${DEVICE_SOURCES}
    ${BOARD_SOURCES}
    ${UCOS_SOURCES}
    ${DRIVER_SOURCES}
)
target_include_directories(spark1_datalogger PRIVATE ${INCLUDE_DIRS})
target_compile_definitions(spark1_datalogger PRIVATE ${MCU_DEFINES})
target_compile_options(spark1_datalogger PRIVATE
    -Wall -Wextra -Wno-unused-parameter -ffunction-sections -fdata-sections -fno-common)
target_link_options(spark1_datalogger PRIVATE
    -T${CMAKE_SOURCE_DIR}/STM32F407ZGTx_FLASH.ld
    -Wl,--gc-sections -Wl,-Map=$<TARGET_FILE_DIR:spark1_datalogger>/spark1_datalogger.map
    -Wl,--print-memory-usage
)
set_target_properties(spark1_datalogger PROPERTIES OUTPUT_NAME "spark1_datalogger" SUFFIX ".elf"
                      LINK_DEPENDS ${LINKER_SCRIPT})
add_custom_command(TARGET spark1_datalogger POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O ihex $<TARGET_FILE:spark1_datalogger> spark1_datalogger.hex
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:spark1_datalogger> spark1_datalogger.bin
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:spark1_datalogger>
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    COMMENT "生成 spark1_datalogger.hex / .bin")

# ------------------------------------------------------------------ 生成 hex / bin
add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O ihex   $<TARGET_FILE:${PROJECT_NAME}> ${PROJECT_NAME}.hex
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${PROJECT_NAME}> ${PROJECT_NAME}.bin
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:${PROJECT_NAME}>
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    COMMENT "生成 .hex / .bin 并打印尺寸"
)

# ------------------------------------------------------------------ 对照固件（bringup）
# 不跑 uC/OS-II 的最小点灯程序，用来区分“板级/工具链问题”和“移植层问题”。
#   cmake --build build/Debug --target bringup_led
add_executable(bringup_led
    samples/bringup_led/bringup_led.c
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
)
target_include_directories(bringup_led PRIVATE ${INCLUDE_DIRS})
target_compile_definitions(bringup_led PRIVATE ${MCU_DEFINES})
target_compile_options(bringup_led PRIVATE -Wall -Wextra -ffunction-sections -fdata-sections -fno-common)
target_link_options(bringup_led PRIVATE
    -T${LINKER_SCRIPT} --specs=nano.specs --specs=nosys.specs
    -Wl,--gc-sections -Wl,-Map=bringup_led.map
    -Wl,--print-memory-usage -Wl,--no-warn-rwx-segments)
set_target_properties(bringup_led PROPERTIES OUTPUT_NAME "bringup_led" SUFFIX ".elf" LINK_DEPENDS ${LINKER_SCRIPT})
add_custom_command(TARGET bringup_led POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O ihex   $<TARGET_FILE:bringup_led> bringup_led.hex
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:bringup_led> bringup_led.bin
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:bringup_led>
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    COMMENT "生成 bringup_led.hex / .bin")

# ------------------------------------------------------------------ 浮点上下文自检固件
# 验证 PendSV 真的保存/恢复了 S16-S31。命中硬件时用 tools/verify-fpu.sh 读结果。
#   cmake --build build/Debug --target fpu_context
add_executable(fpu_context
    samples/fpu_context/fpu_context.c
    ${COMMON_SOURCES}
    ${IT_SOURCES}
    ${CORE_SOURCES}
    ${DEVICE_SOURCES}
    ${BOARD_SOURCES}
    ${UCOS_SOURCES}
    ${DRIVER_SOURCES}
)
target_include_directories(fpu_context PRIVATE ${INCLUDE_DIRS})
target_compile_definitions(fpu_context PRIVATE ${MCU_DEFINES})
target_compile_options(fpu_context PRIVATE -Wall -Wextra -Wno-unused-parameter
                       -ffunction-sections -fdata-sections -fno-common)
target_link_options(fpu_context PRIVATE
    -T${LINKER_SCRIPT} --specs=nano.specs --specs=nosys.specs
    -Wl,--gc-sections -Wl,-Map=fpu_context.map
    -Wl,--print-memory-usage -Wl,--no-warn-rwx-segments)
set_target_properties(fpu_context PROPERTIES OUTPUT_NAME "fpu_context" SUFFIX ".elf"
                      LINK_DEPENDS ${LINKER_SCRIPT})
add_custom_command(TARGET fpu_context POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O ihex   $<TARGET_FILE:fpu_context> fpu_context.hex
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:fpu_context> fpu_context.bin
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:fpu_context>
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    COMMENT "生成 fpu_context.hex / .bin")

# ------------------------------------------------------------------ SPI Flash 自检固件
# W25Q64：JEDEC ID、4 KB 扇区擦除、页写读回比对。会擦最后 4 个扇区。
#   cmake --build build/Debug --target flash_test
add_executable(flash_test
    samples/flash_test/flash_test.c
    app/log_store.c                     # 日志层（自检要测它）
    ${COMMON_SOURCES}
    ${CORE_SOURCES}
    ${DEVICE_SOURCES}
    ${BOARD_SOURCES}
    ${DRIVER_SOURCES}
)
target_include_directories(flash_test PRIVATE ${INCLUDE_DIRS})
target_compile_definitions(flash_test PRIVATE ${MCU_DEFINES})
target_compile_options(flash_test PRIVATE -Wall -Wextra -Wno-unused-parameter
                       -ffunction-sections -fdata-sections -fno-common)
target_link_options(flash_test PRIVATE
    -T${CMAKE_SOURCE_DIR}/STM32F407ZGTx_FLASH.ld
    -Wl,--gc-sections -Wl,-Map=$<TARGET_FILE_DIR:flash_test>/flash_test.map
    -Wl,--print-memory-usage
)
set_target_properties(flash_test PROPERTIES OUTPUT_NAME "flash_test" SUFFIX ".elf"
                      LINK_DEPENDS ${LINKER_SCRIPT})
add_custom_command(TARGET flash_test POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O ihex $<TARGET_FILE:flash_test> flash_test.hex
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:flash_test> flash_test.bin
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:flash_test>
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    COMMENT "生成 flash_test.hex / .bin")

# ------------------------------------------------------------------ 配置存储自检固件
# 追加写、CRC 校验、坏记录回退、写满擦除。会擦写 Flash 最后一个扇区。
#   cmake --build build/Debug --target cfg_test
add_executable(cfg_test
    samples/cfg_test/cfg_test.c
    ${COMMON_SOURCES}
    ${CORE_SOURCES}
    ${DEVICE_SOURCES}
    ${BOARD_SOURCES}
    ${DRIVER_SOURCES}
)
target_include_directories(cfg_test PRIVATE ${INCLUDE_DIRS})
target_compile_definitions(cfg_test PRIVATE ${MCU_DEFINES})
target_compile_options(cfg_test PRIVATE -Wall -Wextra -Wno-unused-parameter
                       -ffunction-sections -fdata-sections -fno-common)
target_link_options(cfg_test PRIVATE
    -T${CMAKE_SOURCE_DIR}/STM32F407ZGTx_FLASH.ld
    -Wl,--gc-sections -Wl,-Map=$<TARGET_FILE_DIR:cfg_test>/cfg_test.map
    -Wl,--print-memory-usage
)
set_target_properties(cfg_test PROPERTIES OUTPUT_NAME "cfg_test" SUFFIX ".elf"
                      LINK_DEPENDS ${LINKER_SCRIPT})
add_custom_command(TARGET cfg_test POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O ihex $<TARGET_FILE:cfg_test> cfg_test.hex
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:cfg_test> cfg_test.bin
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:cfg_test>
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    COMMENT "生成 cfg_test.hex / .bin")

# ------------------------------------------------------------------ 显示屏自检固件
# 填色、读回 GRAM 比对、测全屏帧时间。
#   cmake --build build/Debug --target lcd_test
add_executable(lcd_test
    samples/lcd_test/lcd_test.c
    ${COMMON_SOURCES}
    ${CORE_SOURCES}
    ${DEVICE_SOURCES}
    ${BOARD_SOURCES}
    ${DRIVER_SOURCES}
)
target_include_directories(lcd_test PRIVATE ${INCLUDE_DIRS})
target_compile_definitions(lcd_test PRIVATE ${MCU_DEFINES})
target_compile_options(lcd_test PRIVATE -Wall -Wextra -Wno-unused-parameter
                       -ffunction-sections -fdata-sections -fno-common)
target_link_options(lcd_test PRIVATE
    -T${CMAKE_SOURCE_DIR}/STM32F407ZGTx_FLASH.ld
    -Wl,--gc-sections -Wl,-Map=$<TARGET_FILE_DIR:lcd_test>/lcd_test.map
    -Wl,--print-memory-usage
)
set_target_properties(lcd_test PROPERTIES OUTPUT_NAME "lcd_test" SUFFIX ".elf"
                      LINK_DEPENDS ${LINKER_SCRIPT})
add_custom_command(TARGET lcd_test POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O ihex $<TARGET_FILE:lcd_test> lcd_test.hex
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:lcd_test> lcd_test.bin
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:lcd_test>
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    COMMENT "生成 lcd_test.hex / .bin")

# ------------------------------------------------------------------ 传感器自检固件
# 通过 sensor v1 接口读 ICM-20608，把结果写进 RAM 全局并用串口打印。
#   cmake --build build/Debug --target sensor_read
add_executable(sensor_read
    samples/sensor_read/sensor_read.c
    ${COMMON_SOURCES}
    ${CORE_SOURCES}
    ${DEVICE_SOURCES}
    ${BOARD_SOURCES}
    ${DRIVER_SOURCES}
)
target_include_directories(sensor_read PRIVATE ${INCLUDE_DIRS})
target_compile_definitions(sensor_read PRIVATE ${MCU_DEFINES})
target_compile_options(sensor_read PRIVATE -Wall -Wextra -Wno-unused-parameter
                       -ffunction-sections -fdata-sections -fno-common)
target_link_options(sensor_read PRIVATE
    -T${CMAKE_SOURCE_DIR}/STM32F407ZGTx_FLASH.ld
    -Wl,--gc-sections -Wl,-Map=$<TARGET_FILE_DIR:sensor_read>/sensor_read.map
    -Wl,--print-memory-usage
)
set_target_properties(sensor_read PROPERTIES OUTPUT_NAME "sensor_read" SUFFIX ".elf"
                      LINK_DEPENDS ${LINKER_SCRIPT})
add_custom_command(TARGET sensor_read POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O ihex $<TARGET_FILE:sensor_read> sensor_read.hex
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:sensor_read> sensor_read.bin
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:sensor_read>
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    COMMENT "生成 sensor_read.hex / .bin")

# ------------------------------------------------------------------ 总线自检固件
# 扫描两条软 I²C 总线并把结果打印到 ST-Link 虚拟串口。
#   cmake --build build/Debug --target bus_scan
add_executable(bus_scan
    samples/bus_scan/bus_scan.c
    ${COMMON_SOURCES}
    ${CORE_SOURCES}
    ${DEVICE_SOURCES}
    ${BOARD_SOURCES}
    ${DRIVER_SOURCES}
)
target_include_directories(bus_scan PRIVATE ${INCLUDE_DIRS})
target_compile_definitions(bus_scan PRIVATE ${MCU_DEFINES})
target_compile_options(bus_scan PRIVATE -Wall -Wextra -Wno-unused-parameter
                       -ffunction-sections -fdata-sections -fno-common)
target_link_options(bus_scan PRIVATE
    -T${LINKER_SCRIPT} --specs=nano.specs --specs=nosys.specs
    -Wl,--gc-sections -Wl,-Map=bus_scan.map
    -Wl,--print-memory-usage -Wl,--no-warn-rwx-segments)
set_target_properties(bus_scan PROPERTIES OUTPUT_NAME "bus_scan" SUFFIX ".elf"
                      LINK_DEPENDS ${LINKER_SCRIPT})
add_custom_command(TARGET bus_scan POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O ihex   $<TARGET_FILE:bus_scan> bus_scan.hex
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:bus_scan> bus_scan.bin
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:bus_scan>
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    COMMENT "生成 bus_scan.hex / .bin")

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
        COMMAND ${STM32_PROGRAMMER_CLI} -c port=SWD -w $<TARGET_FILE:${PROJECT_NAME}> -v -rst
        DEPENDS ${PROJECT_NAME}
        COMMENT "用 ST-Link 烧写主固件（STM32_Programmer_CLI）"
        VERBATIM
    )
    # connect-under-reset：程序跑飞 / 进了低功耗 / SWD 连不上时用这个
    add_custom_target(flash-ur
        COMMAND ${STM32_PROGRAMMER_CLI} -c port=SWD mode=UR -w $<TARGET_FILE:${PROJECT_NAME}> -v -rst
        DEPENDS ${PROJECT_NAME}
        COMMENT "用 ST-Link 在复位状态下烧写（connect under reset）"
        VERBATIM
    )

    # ── 对照固件 ──
    add_custom_target(flash-bringup
        COMMAND ${STM32_PROGRAMMER_CLI} -c port=SWD -w $<TARGET_FILE:bringup_led> -v -rst
        DEPENDS bringup_led
        COMMENT "烧写对照固件 bringup_led（纯 HAL 点灯，验证板子）"
        VERBATIM
    )
    add_custom_target(flash-bringup-ur
        COMMAND ${STM32_PROGRAMMER_CLI} -c port=SWD mode=UR -w $<TARGET_FILE:bringup_led> -v -rst
        DEPENDS bringup_led
        COMMENT "复位状态下烧写对照固件 bringup_led"
        VERBATIM
    )

    # 只读芯片信息，用来确认 SWD 通不通
    add_custom_target(probe
        COMMAND ${STM32_PROGRAMMER_CLI} -c port=SWD
        COMMENT "读取目标芯片信息"
        VERBATIM
    )
    message(STATUS "烧写目标 flash / flash-ur / flash-bringup / probe 可用: ${STM32_PROGRAMMER_CLI}")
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
