# 决策：sensor 子系统只做 v1

状态：当前有效。范围：`device/sensor/`。对应需求：DL-03。

## 问题与约束

Zephyr 4.5 的 sensor 驱动接口有两套并存：

- **v1**：`struct sensor_driver_api` 里的 `sample_fetch` + `channel_get`，
  应用侧 `sensor_sample_fetch(dev, chan)` + `sensor_channel_get(dev, chan, struct sensor_value *)`。
- **v2（异步/流式）**：基于 RTIO 的 `sensor_read`、`sensor_stream`、`struct rtio_iodev`、
  `sensor_decode`、回调 `sensor_processing_with_callback`。

两套接口的模型完全不同：v1 是"拉"（应用触发一次转换再取结果），v2 是"流"
（提交读请求，完成回调里取数据）。同时实现等于维护两套驱动适配层。

约束：本项目要在 uC/OS-II 上复现 `spark1_datalogger`，那套代码用的是 v1；
uC/OS-II 没有 RTIO 这种异步 I/O 框架，v2 的工作模式需要额外的执行器与队列，
对 200 Hz 轮询采样没有收益。

## 决定与理由

**只实现 v1**：`sample_fetch` + `channel_get` + `struct sensor_value`，
外加本项目需要的整数单位换算。

依据（可复核）：Zephyr 侧 `apps/spark1_datalogger/src/dl_sensors.c` 只调用
`sensor_sample_fetch()` 与 `sensor_channel_get()`；三个驱动源文件
（`apps/spark1_periph/src/{icm20608,ap3216c,aht21}.c`）里 `rtio`/`iodev`/`sensor_read`
出现次数都是 0。也就是说参考实现完全没有用到 v2。

同时省略的还有 v1 里本项目用不到的部分：`attr_set`/`attr_get`（量程与采样率在实例配置里定死）、
`trigger_set`（不用数据就绪中断，三个传感器都是轮询）、`get_decoder`（那是 v2 流式解码用）。

`struct sensor_value` 保留 `val1`（整数）+ `val2`（百万分之一）的两字段形式，
与 Zephyr 一致，这样参考实现里的换算代码可以照搬。

## 影响与退出条件

收益：接口小（两个函数指针）、与参考实现同构、驱动代码可以直接对照 Zephyr 侧写。

限制：

- 将来若要接 Zephyr 上游驱动或迁移回去，v2 部分需要重写；
- 没有 `attr_set`，所以**采样率与量程不能在运行时改**——本项目把它放进了设备实例配置，
  改量程要改 `board/devices.c` 重新编译。真需要运行时改时，加一个 `attr_set` 即可，
  不影响已有驱动。

退出条件：出现"必须运行时改量程/采样率"或"要用数据就绪中断做低功耗触发"的需求时，
再评估补 `attr_set` / `trigger_set`。

## 现行约束与入口

- 接口：`device/sensor/sensor.h`
- 换算实现：`device/sensor/sensor.c`
- 需求：[DL-03](../requirements/datalogger.md)
- 参考实现：Zephyr 侧 `apps/spark1_datalogger/src/dl_sensors.c`
