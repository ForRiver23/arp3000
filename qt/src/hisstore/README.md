# arp_hisstore 历史存储

对应 NS3000 的 hisdatatodbserver。从实时库读遥测断面，按 `HTDAYSTORE` 的登记采样，把每天的统计写进 `HTDAYSTORE_DATA`。事件日志（`HTCOSLOG`、`HTSOELOG`、`HTBREAKLIMITLOG`、`HTOPERATIONLOG`）由 `scada` 进程写，不在这里。

## 目标

| 目标 | 类别 | ctest 名 | 说明 |
| --- | --- | --- | --- |
| `arp_hisstore` | 产品程序 | | 历史存储进程 |
| `arp_hisstore_core` | 库 | | 曲线编码、日统计、时钟、写库、采样器 |
| `arp_hisstore_check` | 自检 | `hisstore` | 单元核对加一次完整的进程级运行 |

库名不能是 `arp_hisstore`，那是产品程序的名字。

## 目录

- `include/arp/hisstore/`：公开头文件。`curve_codec.h`、`clock.h`、`day_record.h`、`history_writer.h`、`recorder.h`。
- `src/`：实现。`hisstore_main.cpp` 是产品程序的入口。
- `tests/`：自检 `hisstore_check.cpp` 和合成夹具 `hisstore_fixture.sql`。夹具里的站、间隔、设备、遥测名都是测试名。

## 进程参数

```
arp_hisstore --instance <实例名> --db-config <ini> [选项]
```

| 选项 | 说明 |
| --- | --- |
| `--instance <名>` | 实时库实例名，必填。和 `arp_rtdbmng --instance` 一致 |
| `--db-config <ini>` | 数据库连接配置，必填。口令从 ini 的 `password_env` 指定的环境变量读，不写在 ini 里 |
| `--tick-ms <n>` | 采样间隔，真实毫秒，缺省 1000 |
| `--flush-ms <n>` | 写库间隔，真实毫秒，缺省 60000 |
| `--run-for-ms <n>` | 运行 n 毫秒后退出，0 表示直到收到 SIGINT 或 SIGTERM |
| `--attach-timeout-ms <n>` | 等实时库宿主建段的时间，缺省 10000 |
| `--clock-start-ms <n>` | **仅自检**：虚拟时间起点，Unix 毫秒。产品运行时不要给 |
| `--clock-scale <x>` | **仅自检**：虚拟时间倍率，缺省 1。只在给了 `--clock-start-ms` 时起作用 |
| `--help`、`--version` | 显示帮助或版本，返回 0 |

退出码：0 正常；1 参数错；2 附着实时库失败；3 数据库不可用；4 读取登记失败；5 退出时写库失败，内存里未写的数据丢失。

## 存储规则

- 登记来自 `HTDAYSTORE`。`SIGTYPE = 1` 的点按 `SIGID` 当作 `YCSIGNALID`，从实时库读遥测断面。`SIGTYPE = 3`（遥脉）的断面还没有进实时库，目前跳过并在 stderr 说明。`STOREPERIOD` 按分钟理解，必须能整除 1440。
- 每 `tick` 读一次断面。断面的 `STATUS` 按 `arp/scada/quality.h` 判定：阻塞、非当前值、无效三类之一，就是无效品质，不进入统计。
- 一天按存储周期切成时段。时段内第一次有效采样定为该时段的值。没有有效值的时段是缺数。
- 统计只由时段值算出：
  - `MAXVALUE`、`MINVALUE`：时段值的最大、最小。`MAXTIME`、`MINTIME`：第一次出现的时段起始时间。
  - `AVGVALUE`：时段值的平均。`SUMVALUE`：时段值之和。
  - `PEAKVALUE`、`VALLEYVALUE`：暂与 `MAXVALUE`、`MINVALUE` 相同，分时峰谷规则以后按报表需要补。
- 整点值 `CLOCKVALUE`：第 h 项是第 h 个整点内最后一个有效时段的值，没有则缺数。
- `CLOCKMETER`：遥测没有表底，写 NULL。遥脉的整点表底以后再补。
- 没有任何有效值的日子仍然写一行，统计列为 NULL，曲线和整点值全是缺数。这样可以区分「没采样」和「采样了但无效」。
- 写库：每个 `LINKID` + `YMD` 一行。已有行就更新，没有就插入。`ID` 与 `LINKID` 相同。`YMD` 是本地零点。
- 写库失败：先重连一次再写。仍失败就保留待写状态，内存里的日数据不丢，下一次 flush 再写。已经写完、且不是当天的日数据从内存移除。
- 启动：先读回当天已有的曲线，恢复时段值，所以重启不会把当天已写的部分覆盖掉。读回只支持 `sqlite` 和 `mysql`，其他驱动会在 stderr 提示，当天从空开始。

## 曲线编码

`CURVEVALUE` 和 `CLOCKVALUE` 用 `arp::hisstore::CurveCodec`，版本 1，定义见 `include/arp/hisstore/curve_codec.h`：

```
qint32 魔数 0x43525631（"CRV1"）
qint32 版本 1
qint32 点数 N（0 到 10000）
N 个 double，缺数为 NaN
```

QDataStream，版本 `Qt_5_0`，大端。解码时魔数、版本、点数和长度任一不符就整体失败。

`CURVEVALUE` 的点数等于一天的时段数，例如 5 分钟周期为 288 点。`CLOCKVALUE` 为 24 点。

报表和画面以后读这两列，用 `CurveCodec::decode`。

## 与报表的关系

- `qt/src/report` 目前只把 `CURVEVALUE` 当作列选出来，没有解码约定，所以本模块定了版本 1 的格式。
- `qt/src/canvas/src/chart_data_service.cpp` 的 `decodeCurveValues` 读的是没有魔数和版本的旧布局（`qint32` 点数加 double）。它和本格式不兼容，L4 接入时要改用 `CurveCodec::decode`。在改之前，画面读到的会是空的占位曲线。
- 报表的历史列（`HTDAYSTORE_DATA.*`）用的 `MAXVALUE`、`MINVALUE`、`AVGVALUE`、`SUMVALUE` 与本模块写的统计同名同义。

## 数据库方言

- `sqlite`、`mysql`：日期字面量为 `'yyyy-MM-dd HH:mm:ss'`，二进制为 `X'十六进制'`。已在 SQLite 上自检通过。
- `oracle`、`dameng`：日期为 `TO_DATE(..., 'YYYY-MM-DD HH24:MI:SS')`，二进制为 `TO_BLOB(HEXTORAW(...))`。**本机没有 Oracle 和达梦服务器，这两套语句未验证。**
- SQL 里只有数字和固定文本，没有用户输入，不做转义。

## 已知限制

- 遥脉（`SIGTYPE = 3`）的断面还没有进实时库，目前不存。L2 补上遥脉断面后，再把 `SIGTYPE = 3` 接进来。
- `STOREPERIOD` 的单位按分钟理解，这一点没有文档依据，需要确认。
- 夏令时切换日的时段会错开一小时。本部署不跨夏令时。
- Oracle 和达梦的写库与读回未在本机验证。
- 库连接断开时，内存里的当天数据会保留，但进程退出前如果一直连不上，这些数据会在退出时丢失（退出码 5）。
- 产品程序的采样用的是墙钟或加速时钟的虚拟时间。断面的 `CURRENTTIMETAG` 不参与统计。

## 自检

```
arp_hisstore_check <arp_rtdbmng> <arp_hisstore> <arp_db_sqlite 驱动> <01_schema.sql> \
                   <synthetic_fixture.sql> <hisstore_fixture.sql>
ctest -R hisstore
```

自检分两段。

1. 单元核对，不起进程：曲线编码往返与拒绝错误格式；日记录的首次有效采样、品质无效不进统计、统计值、时段起始时间、整点值。
2. 进程核对：起 `arp_rtdbmng`，本进程附着后写点 1 的有效断面 12.5、点 2 的无效断面。用加速时钟从 23:50 起跑 `arp_hisstore`，过午夜。核对 `HTDAYSTORE_DATA` 的 4 行：统计值、时间、两天的曲线解码结果、整点值，点 2 没有统计。再用同样的时钟起点重跑一次，核对行数不变、统计不变。
