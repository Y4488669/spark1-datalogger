/**
  ******************************************************************************
  * @file    sampler.h
  * @brief   三个采样任务 + 消息队列消费者
  *
  *          分工（优先级数字越小越高）：
  *            Task_SampleFast (200 Hz)：ICM-20608 加速度/角速度/模温
  *            Task_SampleMed  ( 10 Hz)：AP3216C 光照/红外/接近
  *            Task_SampleSlow (  1 Hz)：AHT21 温度/湿度
  *            Task_SampleOut  (最低)  ：从消息队列取样本、聚合并打印
  *
  *          两个传感器共用 I²C2，事务用互斥量保护（PIP 比使用者都高）。
  *          采样任务里**不做打印**：115200 的串口发一行要几毫秒，会把 5 ms 的周期冲垮。
  *          样本先进 OSQ，由最低优先级的输出任务慢慢发。
  *
  *          周期精度用 DWT 周期计数器做截止时间，节拍只用来粗睡（见 board/dwt.h）。
  ******************************************************************************
  */

#ifndef APP_SAMPLER_H_
#define APP_SAMPLER_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** 样本来源 */
#define SAMP_SRC_ICM   0u
#define SAMP_SRC_AP    1u
#define SAMP_SRC_AHT   2u

/** 队列里的一条样本（24 字节，OSQ 深度见 app_cfg.h） */
typedef struct {
    uint32_t t_us;      /* 采样时刻低位（微秒） */
    uint16_t t_hi;      /* 采样时刻高位：合起来是单调 48 位微秒（8.9 年不回绕） */
    uint16_t seq;       /* 该来源自己的序号 */
    uint8_t  src;       /* SAMP_SRC_* */
    uint8_t  q0;        /* 该来源的附加状态（AHT21：状态字节；其余为 0） */
    int32_t  v[4];      /* 各来源含义不同，见 sampler.c */
} samp_msg_t;

/**
  * @brief 取单调递增的微秒时间戳（48 位有效）
  * @note  DWT 是 32 位**周期**计数，168 MHz 下 25.6 秒就回绕一次，
  *        直接拿它除出来的微秒数在总线协议里没法用（接收端分不清回绕与落后）。
  *        这里用临界区累加每次的周期差，得到一个单调的微秒计数。
  */
uint64_t Sampler_NowUs(void);

/**
  * @brief 创建消息队列、I²C 互斥量与四个任务
  * @note  由 SYS_INIT 注册在 POST_KERNEL 级：OSQCreate()/OSMutexCreate() 需要
  *        OSInit() 建好的空闲链。任务在 OSStart() 之前建好即可。
  */
int Sampler_Init(void);

/* ---------------------------------------------- 供 tools/verify-sampler.sh 读 */
/* 全部 volatile：这些量由任务写、由调试器读，编译器不能缓存 */

extern volatile uint32_t g_samp_fast_period_us;   /* 本来源的周期设定 */
extern volatile uint32_t g_samp_med_period_us;
extern volatile uint32_t g_samp_slow_period_us;

extern volatile uint32_t g_samp_fast_count;       /* 各来源已采样次数 */
extern volatile uint32_t g_samp_med_count;
extern volatile uint32_t g_samp_slow_count;

extern volatile uint32_t g_samp_posted;           /* 成功投进队列的样本数 */
extern volatile uint32_t g_samp_post_fail;        /* 队列满而投失败的次数（应为 0） */
extern volatile uint32_t g_samp_consumed;         /* 输出任务取走的样本数 */
extern volatile uint32_t g_samp_overrun;          /* 错过截止时间的次数（应为 0） */
extern volatile uint32_t g_samp_i2c_err;          /* 传感器读失败的次数 */
extern volatile uint32_t g_samp_seq_gap;
extern volatile uint32_t g_task_out_stage;          /* 消费侧看到序号断号的次数（应为 0） */

extern volatile uint32_t g_samp_period_min_us;    /* 实测最小间隔（200 Hz 那个任务） */
extern volatile uint32_t g_samp_period_max_us;    /* 实测最大间隔 */
extern volatile uint32_t g_samp_period_last_us;
/* 醒来时比截止时间晚了多少纳秒。周期用 µs 计量会把 1 µs 以内的偏差都抹平，
 * 这个量才是真实的唤醒抖动。 */
extern volatile uint32_t g_samp_late_min_ns;
extern volatile uint32_t g_samp_late_max_ns;

extern volatile int32_t  g_samp_icm_mg[3];        /* 最近一帧加速度（毫重力） */
extern volatile int32_t  g_samp_icm_ddps[3];      /* 最近一帧角速度（0.1 度/秒） */
extern volatile int32_t  g_samp_ap_als;           /* 最近一帧光照（原始计数） */
extern volatile int32_t  g_samp_ap_prox;          /* 最近一帧接近（原始计数） */
extern volatile int32_t  g_samp_aht_temp_mc;      /* 最近一帧温度（毫摄氏度） */
extern volatile int32_t  g_samp_aht_hum_mppm;     /* 最近一帧湿度（ppm） */

#ifdef __cplusplus
}
#endif

#endif /* APP_SAMPLER_H_ */
