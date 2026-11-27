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

set(OPTIMIZATION -O2)
set(DEBUG_FLAGS  -g3)

# ------------------------------------------------------------------ 头文件路径
set(INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/USER
    ${CMAKE_SOURCE_DIR}/APP
    ${CMAKE_SOURCE_DIR}/BSP
    ${CMAKE_SOURCE_DIR}/uCOS-II/Source
    ${CMAKE_SOURCE_DIR}/uCOS-II/Ports
    ${CMAKE_SOURCE_DIR}/Drivers/CMSIS/Include
    ${CMAKE_SOURCE_DIR}/Drivers/CMSIS/Device/Include
    ${CMAKE_SOURCE_DIR}/Drivers/STM32F4xx_HAL_Driver/Inc
)

# ------------------------------------------------------------------ 源文件
# 应用 + 板级 + 中断
set(APP_SOURCES
    USER/main.c
    USER/stm32f4xx_it.c
    BSP/bsp.c
    BSP/clock.c
    BSP/led.c
    APP/app.c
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
    Drivers/CMSIS/Device/Source/startup_stm32f407xx.s
    Drivers/CMSIS/Device/Source/system_stm32f4xx.c
    Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal.c
    Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_cortex.c
    Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_rcc.c
    Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_rcc_ex.c
    Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_gpio.c
    Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_pwr.c
    Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_pwr_ex.c
    Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_flash.c
    Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_flash_ex.c
    Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_dma.c
    Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_dma_ex.c
    Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_exti.c
)

# ------------------------------------------------------------------ 可执行文件
add_executable(${PROJECT_NAME}
    ${APP_SOURCES}
    ${UCOS_SOURCES}
    ${DRIVER_SOURCES}
)

target_include_directories(${PROJECT_NAME} PRIVATE ${INCLUDE_DIRS})
target_compile_definitions(${PROJECT_NAME} PRIVATE ${MCU_DEFINES})
target_compile_options(${PROJECT_NAME} PRIVATE
    ${OPTIMIZATION}
    ${DEBUG_FLAGS}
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

# ------------------------------------------------------------------ 生成 hex / bin
add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O ihex   $<TARGET_FILE:${PROJECT_NAME}> ${PROJECT_NAME}.hex
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${PROJECT_NAME}> ${PROJECT_NAME}.bin
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:${PROJECT_NAME}>
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    COMMENT "生成 .hex / .bin 并打印尺寸"
)

# ------------------------------------------------------------------ 烧写
# STM32CubeProgrammer CLI（ST-Link）
find_program(STM32_PROGRAMMER_CLI
    NAMES STM32_Programmer_CLI
    HINTS /opt/st/stm32cubeclt_*/STM32CubeProgrammer/bin
          "/opt/STMicroelectronics/STM32Cube/STM32CubeProgrammer/bin"
          "$ENV{HOME}/STMicroelectronics/STM32Cube/STM32CubeProgrammer/bin"
)

if(STM32_PROGRAMMER_CLI)
    add_custom_target(flash
        COMMAND ${STM32_PROGRAMMER_CLI} -c port=SWD -w $<TARGET_FILE:${PROJECT_NAME}> -v -rst
        DEPENDS ${PROJECT_NAME}
        COMMENT "用 ST-Link 烧写（STM32_Programmer_CLI）"
    )
    message(STATUS "烧写目标 flash 可用: ${STM32_PROGRAMMER_CLI}")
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
