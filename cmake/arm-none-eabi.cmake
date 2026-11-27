#
# CMake 交叉编译工具链文件：arm-none-eabi-gcc + STM32F407 (Cortex-M4)
#
# 用法：
#   cmake -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/arm-none-eabi.cmake
#   cmake --build build
#
# 工具链查找顺序：
#   1) -DARM_TOOLCHAIN_DIR=/path/to/bin  或 环境变量 ARM_TOOLCHAIN_DIR
#   2) PATH 中的 arm-none-eabi-gcc
#   3) STM32CubeCLT 默认安装路径
#

set(CMAKE_SYSTEM_NAME      Generic)
set(CMAKE_SYSTEM_PROCESSOR arm)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

set(ARM_TOOLCHAIN_DIR "" CACHE PATH "Directory containing arm-none-eabi-gcc")
if(NOT ARM_TOOLCHAIN_DIR)
    if(DEFINED ENV{ARM_TOOLCHAIN_DIR})
        set(ARM_TOOLCHAIN_DIR "$ENV{ARM_TOOLCHAIN_DIR}")
    endif()
endif()

if(NOT ARM_TOOLCHAIN_DIR)
    find_program(_arm_gcc arm-none-eabi-gcc)
    if(_arm_gcc)
        get_filename_component(ARM_TOOLCHAIN_DIR "${_arm_gcc}" DIRECTORY)
    else()
        # STM32CubeCLT 的默认位置
        file(GLOB _cubeclt_gcc "/opt/st/stm32cubeclt*/GNU-tools-for-STM32/bin/arm-none-eabi-gcc")
        if(_cubeclt_gcc)
            list(GET _cubeclt_gcc 0 _arm_gcc)
            get_filename_component(ARM_TOOLCHAIN_DIR "${_arm_gcc}" DIRECTORY)
        endif()
    endif()
endif()

if(NOT ARM_TOOLCHAIN_DIR)
    message(FATAL_ERROR "找不到 arm-none-eabi-gcc，请设置 -DARM_TOOLCHAIN_DIR=... 或把它加入 PATH")
endif()

message(STATUS "ARM toolchain: ${ARM_TOOLCHAIN_DIR}")

set(CMAKE_C_COMPILER     "${ARM_TOOLCHAIN_DIR}/arm-none-eabi-gcc")
set(CMAKE_ASM_COMPILER   "${ARM_TOOLCHAIN_DIR}/arm-none-eabi-gcc")
set(CMAKE_CXX_COMPILER   "${ARM_TOOLCHAIN_DIR}/arm-none-eabi-g++")
set(CMAKE_OBJCOPY        "${ARM_TOOLCHAIN_DIR}/arm-none-eabi-objcopy")
set(CMAKE_SIZE           "${ARM_TOOLCHAIN_DIR}/arm-none-eabi-size")
set(CMAKE_OBJDUMP        "${ARM_TOOLCHAIN_DIR}/arm-none-eabi-objdump")
set(CMAKE_AR             "${ARM_TOOLCHAIN_DIR}/arm-none-eabi-ar")
set(CMAKE_RANLIB         "${ARM_TOOLCHAIN_DIR}/arm-none-eabi-ranlib")

# ---------------------------------------------------------------- CPU 参数
# -mfloat-abi=soft：不使用硬件 FPU。
#   uC/OS-II 的 CM3/M4 移植层只保存 R4-R11，不保存 FPU 的 S16-S31，
#   所以必须保证任何任务都不会有 VFP 寄存器跨越上下文切换。
#   全部用软件浮点就绝对安全（LED 例程本身也不用浮点）。
set(CPU_FLAGS "-mcpu=cortex-m4 -mthumb -mfloat-abi=soft")

set(CMAKE_C_FLAGS_INIT   "${CPU_FLAGS} -std=gnu11")
set(CMAKE_ASM_FLAGS_INIT "${CPU_FLAGS}")
set(CMAKE_CXX_FLAGS_INIT "${CPU_FLAGS}")

# 不需要 CMake 去链接试运行
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
