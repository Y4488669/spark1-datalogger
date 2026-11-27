/*
 * 星火一号 STM32F407ZGTx 链接脚本（GNU ld）
 *
 *   FLASH : 1024K @ 0x08000000
 *   SRAM1 :  128K @ 0x20000000   (主 RAM，栈/堆/变量)
 *   CCM   :   64K @ 0x10000000   (内核紧耦合 RAM，只能放数据，不能放代码/栈)
 *
 *   与 SDK 中 board/linker_scripts/link.lds 的内存划分保持一致。
 */

ENTRY(Reset_Handler)

MEMORY
{
    FLASH (rx)  : ORIGIN = 0x08000000, LENGTH = 1024K
    RAM   (xrw) : ORIGIN = 0x20000000, LENGTH = 128K
    CCMRAM(xrw) : ORIGIN = 0x10000000, LENGTH = 64K
}

/* 主栈（MSP，中断和启动时使用）。uC/OS-II 的任务栈是静态数组，不走这里 */
_estack = ORIGIN(RAM) + LENGTH(RAM);
_Min_Stack_Size = 0x400;
_Min_Heap_Size  = 0x200;

SECTIONS
{
    .isr_vector : ALIGN(4)
    {
        KEEP(*(.isr_vector))
    } >FLASH

    .text : ALIGN(4)
    {
        *(.text)
        *(.text*)
        *(.glue_7)
        *(.glue_7t)
        *(.eh_frame)
        KEEP(*(.init))
        KEEP(*(.fini))
        . = ALIGN(4);
        _etext = .;
    } >FLASH

    .rodata : ALIGN(4)
    {
        *(.rodata)
        *(.rodata*)
        . = ALIGN(4);
    } >FLASH

    .ARM.extab : ALIGN(4)
    {
        *(.ARM.extab* .gnu.linkonce.armextab.*)
    } >FLASH

    .ARM : ALIGN(4)
    {
        __exidx_start = .;
        *(.ARM.exidx*)
        __exidx_end = .;
    } >FLASH

    .preinit_array : ALIGN(4)
    {
        PROVIDE_HIDDEN(__preinit_array_start = .);
        KEEP(*(.preinit_array*))
        PROVIDE_HIDDEN(__preinit_array_end = .);
    } >FLASH

    .init_array : ALIGN(4)
    {
        PROVIDE_HIDDEN(__init_array_start = .);
        KEEP(*(SORT(.init_array.*)))
        KEEP(*(.init_array*))
        PROVIDE_HIDDEN(__init_array_end = .);
    } >FLASH

    .fini_array : ALIGN(4)
    {
        PROVIDE_HIDDEN(__fini_array_start = .);
        KEEP(*(SORT(.fini_array.*)))
        KEEP(*(.fini_array*))
        PROVIDE_HIDDEN(__fini_array_end = .);
    } >FLASH

    /* 已初始化变量的初值在 FLASH 中的位置，由 startup 里的 Reset_Handler 搬到 RAM */
    _sidata = LOADADDR(.data);

    .data : ALIGN(4)
    {
        _sdata = .;
        *(.data)
        *(.data*)
        . = ALIGN(4);
        _edata = .;
    } >RAM AT> FLASH

    .bss : ALIGN(4)
    {
        _sbss = .;
        __bss_start__ = _sbss;
        *(.bss)
        *(.bss*)
        *(COMMON)
        . = ALIGN(4);
        _ebss = .;
        __bss_end__ = _ebss;
    } >RAM

    /* 堆：newlib 的 malloc/sbrk 用（uC/OS-II 内存在静态数组里，一般用不到） */
    ._user_heap_stack : ALIGN(8)
    {
        PROVIDE(end = .);
        PROVIDE(_end = .);
        . = . + _Min_Heap_Size;
        . = . + _Min_Stack_Size;
        . = ALIGN(8);
    } >RAM

    .ARM.attributes 0 : { *(.ARM.attributes) }

    /* 注意：CCMRAM(0x10000000) 没有在这里分配。如果需要把某些不初始化的
       大数组放进 CCM，可自行加段并用 __attribute__((section(".ccmram"))) 指定。
       CCM 只能由内核访问（DMA 不能访问），且不能用来放代码或主栈。 */
}

/* 编译期内存溢出检查 */
ASSERT(_ebss <= _estack - (_Min_Heap_Size + _Min_Stack_Size), "RAM overflow!")
