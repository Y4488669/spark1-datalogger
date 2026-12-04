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

    /* ------------------------------------------------------------------
     * 初始化入口段：SYS_INIT() 与设备的 init entry 都放在这里。
     * 段名格式 .z_init_<级别>_P_<优先级>_SUB_<子优先级>_，
     * 这里按级别分段，每级内用三个 glob 分别匹配 1/2/3 位数的优先级，
     * 使字典序等于数值序（与 Zephyr 的 CREATE_OBJ_LEVEL 同一手法）。
     * 级别的排列顺序必须与 device/init.h 的 enum init_level 一致。
     * ------------------------------------------------------------------ */
    .z_init : ALIGN(4)
    {
        __init_EARLY_start = .;
        KEEP(*(SORT(.z_init_EARLY_P_?_*)));
        KEEP(*(SORT(.z_init_EARLY_P_??_*)));
        KEEP(*(SORT(.z_init_EARLY_P_???_*)));

        __init_PRE_KERNEL_1_start = .;
        KEEP(*(SORT(.z_init_PRE_KERNEL_1_P_?_*)));
        KEEP(*(SORT(.z_init_PRE_KERNEL_1_P_??_*)));
        KEEP(*(SORT(.z_init_PRE_KERNEL_1_P_???_*)));

        __init_PRE_KERNEL_2_start = .;
        KEEP(*(SORT(.z_init_PRE_KERNEL_2_P_?_*)));
        KEEP(*(SORT(.z_init_PRE_KERNEL_2_P_??_*)));
        KEEP(*(SORT(.z_init_PRE_KERNEL_2_P_???_*)));

        __init_POST_KERNEL_start = .;
        KEEP(*(SORT(.z_init_POST_KERNEL_P_?_*)));
        KEEP(*(SORT(.z_init_POST_KERNEL_P_??_*)));
        KEEP(*(SORT(.z_init_POST_KERNEL_P_???_*)));

        __init_APPLICATION_start = .;
        KEEP(*(SORT(.z_init_APPLICATION_P_?_*)));
        KEEP(*(SORT(.z_init_APPLICATION_P_??_*)));
        KEEP(*(SORT(.z_init_APPLICATION_P_???_*)));

        __init_end = .;
    } >FLASH

    /* ------------------------------------------------------------------
     * 设备对象段：DEVICE_DEFINE() 把每个设备放进 .z_device_<设备名>。
     * 这里只保证它们连续成一个数组供遍历与查找，顺序不参与初始化。
     * 初始化顺序见上面的 .z_init 段。
     * ------------------------------------------------------------------ */
    .z_device : ALIGN(4)
    {
        __device_start = .;
        KEEP(*(SORT(.z_device_*)));
        __device_end = .;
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

    /* CCM RAM（0x10000000，64 KB）：内核紧耦合 RAM，取指与数据不再抢同一块总线。
       只能由 CPU 访问（DMA 不能访问），不能放代码与主栈。
       目前只放 FFT 的缓冲（约 23 KB），用 __attribute__((section(".ccmram"))) 指定。
       NOLOAD：这些缓冲每次启动都会重新初始化，不需要进 Flash 镜像。 */
    .ccmram (NOLOAD) : ALIGN(8)
    {
        _sccmram = .;
        *(.ccmram)
        *(.ccmram*)
        . = ALIGN(8);
        _eccmram = .;
    } >CCMRAM
}

/* 编译期内存溢出检查 */
ASSERT(_ebss <= _estack - (_Min_Heap_Size + _Min_Stack_Size), "RAM overflow!")
