# arp_hisstore 历史存储

对应 NS3000 的 hisdatatodbserver。从实时库读断面，按 `HTDAYSTORE` 的登记采样，写进 `HTDAYSTORE_DATA`。事件日志（`HTCOSLOG`、`HTSOELOG`、`HTBREAKLIMITLOG`、`HTOPERATIONLOG`）由 `scada` 进程写，不在这里。

## 目标

| 目标 | 类别 | ctest 名 | 说明 |
| --- | --- | --- | --- |
| `arp_hisstore` | 产品程序 | | 历史存储进程 |
| `arp_hisstore_query` | 库 | | 查询层：存储段、曲线编码、统计、后端接口与查询，不链接 `arp_rtdb` 与 `arp_scada_run` |
| `arp_hisstore_core` | 库 | | 历史存储核心库：在 `arp_hisstore_query` 之上增加实时库采样器 |
| `arp_hisstore_check` | 自检 | `hisstore` | 单元核对，加一次完整的进程运行（分钟级、秒级、遥脉、清理） |
| `arp_hisstore_query_check` | 自检 | `hisstore_query` | 查询准确性：标准答案与参考实现逐点、逐聚合比对，关系库、内存、ClickHouse 三个后端走同一套（ClickHouse 本机对替身，设了 `ARP_CLICKHOUSE_URL` 时另连真实服务端，见「自检」） |
| `arp_hisstore_worker_check` | 自检 | `hisstore_worker` | 查询放到工作线程：4 个工作线程同时各开自己的连接、主线程同时查，结果按位相同；工作线程跑时主线程事件循环照常转；只留最新的查询（被取代的分桶查询提前停下，没开始的作废）；没有接入数据库时报原因 |
| `arp_hisstore_query_perf_check` | 性能实测 | `hisstore_query_perf`（短模式） | 查询快路径（多登记一次读、表底增量、按桶聚合与包络、登记清单）的耗时，与改前的做法比，并核对与逐个查询的结果按位一致。完整规模 `--days 366 --second-days 31` |
| `arp_hisstore_perf_check` | 性能基准 | `hisstore_perf`（短模式） | 外部时钟推进的分钟级与秒级采样、写库耗时、每个周期是否推迟下一次采样；写完后按位核对查询结果与行数。完整规模 `--points 100000`，`--whole-flush` 按改前一次写完 |

库名 `arp_hisstore_core` 与产品名 `arp_hisstore` 不同，这是约定。

## 目录

- `include/arp/hisstore/`：公开头文件。`store_units.h`（单位换算）、`history_point.h`、`history_aggregate.h`、`history_backend.h`（段与后端接口）、`relational_backend.h`、`clickhouse_backend.h`、`history_store_config.h`（历史数据存放位置，读 `history.ini`）、`memory_backend.h`、`history_query.h`、`recorder.h`（分钟级）、`second_recorder.h`（秒级）、`flush_pacer.h`（写库分摊）、`curve_codec.h`、`day_record.h`、`clock.h`。
- `src/`：实现。`hisstore_main.cpp` 是产品程序入口；`clickhouse_http.*` 是 HTTP 与 RowBinary 的收发，`clickhouse_backend.cpp` 是 ClickHouse 后端，`history_store_config.cpp` 读 `history.ini`，`segment_row.*` 是段与行的换算（关系库和 ClickHouse 两个后端共用）。
- `tests/`：自检与合成夹具。夹具里的站、间隔、设备、遥测和遥脉名都是测试名。`fake_clickhouse.*` 是 ClickHouse 的 HTTP 替身。

## 进程参数

```
arp_hisstore --instance <实例名> --db-config <ini> [选项]
```

| 选项 | 说明 |
| --- | --- |
| `--instance <名>` | 实时库实例名，必填，与 `arp_rtdbmng --instance` 一致 |
| `--db-config <ini>` | 数据库连接配置，必填。口令从 ini 的 `password_env` 读，不写在 ini 里 |
| `--history-config <ini>` | 历史数据存放位置（关系库或 ClickHouse，见「历史数据存放位置」）。缺省取 `--db-config` 同目录的 `history.ini`，没有就存关系库 |
| `--tick-ms <n>` | 采样周期，真实毫秒，缺省 1000。固定周期，写库只用两次采样之间的空闲时间 |
| `--flush-ms <n>` | 分钟级写库间隔（每隔这么久开一轮），真实毫秒，缺省 60000 |
| `--second-flush-ms <n>` | 秒级写库间隔（当前小时），真实毫秒，缺省 5000 |
| `--second-deadband <x>` | 秒级死区，缺省 0（无损） |
| `--second-retention-days <n>` | 秒级保留天数，缺省 1095，0 表示不清理 |
| `--minute-retention-days <n>` | 分钟级保留天数，缺省 0（长期保留） |
| `--run-for-ms <n>` | 运行 n 毫秒后退出，0 表示直到收到 SIGINT 或 SIGTERM |
| `--attach-timeout-ms <n>` | 等实时库宿主建段的时间，缺省 10000 |
| `--clock-start-ms <n>`、`--clock-scale <x>` | **仅自检**：虚拟时间起点与倍率。产品运行时不要给 |

退出码：0 正常；1 参数错；2 附着实时库失败；3 数据库不可用；4 读取登记失败；5 退出时写库失败，未写入的数据丢失。

## 历史数据存放位置

历史数据存在哪里由 `history.ini` 决定。它与 `database.ini` 放在同一目录：安装后是 `conf/history.ini`，样例是 `qt/src/hisstore/history.ini.example`（安装后为 `conf/history.ini.example`）。没有这个文件就存在配置库里，与以前一样。`arp_hisstore` 用 `--history-config` 指定其他路径，缺省取 `--db-config` 同目录的文件；运行主程序 `arp_client` 没有这个选项，启动时按 `--db-config` 同目录的文件读，历史查询、曲线、报表都按它建后端。

`backend` 取 `relational`（缺省，与配置库同一个库）或 `clickhouse`（历史数据只存 ClickHouse，配置表仍在配置库）。格式与 `database.ini` 相同：每行「键=值」，不分段，`#` 或 `;` 开头是注释，不认识的键、重复的键都报错。口令不写在文件里，`password` 这个键会被拒绝。

| 键 | 说明 |
| --- | --- |
| `backend` | `relational` 或 `clickhouse`，缺省 `relational` |
| `url` | ClickHouse 的 HTTP 接口，`http://<主机>:<端口>`，端口缺省 8123，只支持 http |
| `database` | ClickHouse 的库名，空时用该用户的缺省库 |
| `user` | ClickHouse 的用户，空时用服务端的缺省用户 |
| `password_env` | 口令所在的环境变量名，现场用 `ARP_DB_PASSWORD`；空时不用口令。写了名字而变量没设时启动报错 |
| `timeout_ms` | 连接、等响应的超时，缺省 30000，范围 100 到 3600000 |

ClickHouse 后端的做法：

- 表是 `HTDAYSTORE_DATA`，建表脚本是 `db/ghlxagc-scada/clickhouse/01_schema.sql`（安装后在 `share/arp3000/db/clickhouse/`）。一行的内容与关系库后端逐字节一样：分钟级一天一行，秒级一小时一行。段与行的换算两个后端共用 `segment_row`。
- 写：一批段一条 `INSERT ... FORMAT RowBinary`。整批先换算，有一段不合法整批都不发。同一段再写一次是覆盖，`ReplacingMergeTree` 按 `(LINKID, YMD)` 去重。
- 读：`SELECT ... FINAL`，边收边解，内存里只有当前一段。
- 清理：ClickHouse 里没有登记表，哪些登记是分钟级、哪些是秒级从配置库的 `HTDAYSTORE` 取；先数要删的段，再 `ALTER TABLE ... DELETE`，等删完才返回。
- 时刻按纪元秒收发，与服务端时区无关。HTTP 是阻塞式的，任何线程都能用，不需要事件循环。
- ClickHouse 连不上时 `arp_hisstore` 只告警，写库失败照原办法重试（先重连再写，仍失败就保留待写的数据）。
- 切换 `backend` 不会把配置库里已有的历史数据搬到 ClickHouse；历史查询只读当前配置的位置。

## 登记

`HTDAYSTORE` 一行是一个存储登记，`ID` 就是 `HTDAYSTORE_DATA.LINKID`。同一个点可以有分钟级和秒级两条登记，各自独立。

| 字段 | 含义 |
| --- | --- |
| `SIGTYPE` | 1 遥测（从 `RTANALOG` 断面取，SIGID 为 YCSIGNALID）；3 遥脉（从 `RTPOWER` 断面取，SIGID 为 YMSIGNALID） |
| `STOREMODE` | 1 分钟级；2 秒级。其他值跳过并在 stderr 提示 |
| `STOREPERIOD` | 分钟级时单位为分钟；秒级时单位为秒。换算只在 `store_units.cpp` 的 `storePeriodMs` 一处做 |

周期必须整除一天（分钟级）或一小时（秒级），否则该登记跳过。

**待确认**：`STOREPERIOD` 的分钟单位已由用户确认，按分钟实现。

## 存放格式

都写进 `HTDAYSTORE_DATA`，不建表不加列。主键 `LINKID` + `YMD` 不变。

前置停了、崩了时，断面上停住的值不当有效样本存：实时库的现场数据心跳停了超过 10 秒（`RtdbMng::dataStale`，心跳见 qt/src/rtdb/README.md「配置版本与现场数据心跳」）时，
分钟级记录器（`Recorder`）这一轮的样本记为无效，秒级记录器（`SecondRecorder`）记下的品质加无效位。心跳是墙上时间，两个记录器都按墙上时间判，不用记录器自己的时钟。
心跳从没写过（没有前置的节点）不算停。

### 分钟级：一天一行

- `YMD` 是本地零点。`CURVEVALUE` 是版本 1 的时段数组（见下），每个时段一个值，缺数的时段为 NaN。
- `CLOCKVALUE`、`CLOCKMETER`：24 个整点值，版本 1 格式。
- 遥测：`CLOCKVALUE` 为第 h 个整点内最后一个有效时段的值，`CLOCKMETER` 为 NULL。
- 遥脉（能量）：`CLOCKMETER` 为整点表底（第 h 个整点内最后一个有效时段的值），`CLOCKVALUE` 为整点增量（本点表底减去前一点表底，两者都有效才有值，第 0 点为缺数）。
- `MAXVALUE` 等统计列是时段值统计（最大、最小及其时间、平均、和），不是时间加权的。

### 秒级：一小时一行

- `YMD` 是整点。`CURVEVALUE` 是版本 2 的变化点。
- 变化点：采样到的值或品质与上一个记录的点不同，就记一个点（毫秒时标、原值、品质）。缺省无损，不做死区过滤；`--second-deadband` 大于 0 时，与上一个点相差不超过死区的值不记，结果是近似的。
- 每个整点都有一行，即使这一小时没有变化。段开头有一个承接点，时间是整点，值是整点前的最后一个值，所以查询只需读当前段和前一段。
- `MAXVALUE`、`MINVALUE`、`MAXTIME`、`MINTIME`、`AVGVALUE`（时间加权）、`SUMVALUE`（时间加权的积分，单位值·小时）由写库时对段内的点算出，供快速汇总。精确查询不依赖它。
- `CLOCKVALUE`、`CLOCKMETER` 为 NULL。

### 曲线编码

`arp::hisstore::CurveCodec`。魔数都是 `0x43525631`（"CRV1"），QDataStream，版本 `Qt_5_0`，大端。

- 版本 1：`qint32` 魔数、`qint32` 版本 1、`qint32` 点数 N（0 到 10000）、N 个 `double`，缺数为 NaN。分钟级的时段数组与整点值都用它。
- 版本 2：`qint32` 魔数、`qint32` 版本 2、`qint32` 点数 N、N 组 `{qint32 相对段起点的毫秒偏移, double 值, qint32 品质}`。偏移在 [0, 2^31) 内。秒级变化点用它。

解码时魔数、版本、点数和长度任一不符就整体失败。报表和画面读这两列时用 `CurveCodec`。

## 后端接口

`arp::hisstore::HistoryBackend`，三个操作：

- `writeSegment(segment)`：按 (linkId, storeMode, startMs) 覆盖同一段。
- `readSegments(linkId, storeMode, fromMs, toMs)`：返回与 [from, to) 有交的段，按起点升序，段内点保持原样。
- `streamSegments(linkIds, storeMode, fromMs, toMs, sink)`：多个登记同一区间一次读，逐段交给 `SegmentSink`，不把整个区间的段装进内存。每个登记的段与 `readSegments` 相同、按起点升序；不同登记之间先后不定，按 `Segment::linkId` 分开。缺省实现逐个登记调 `readSegments`；关系库后端一条语句（`LINKID IN (...)`，一条最多 500 个登记，按 `LINKID`、`YMD` 排序），经 `Database::queryEach` 逐行解码。
- `purgeBefore(storeMode, cutoffMs)`：删除结束时间不晚于截止时间的段，只删对应粒度，返回删除行数。
- `reconnect()`：连接断开后重连。没有连接概念的后端返回真。

实现：

- `RelationalBackend`：经 `arp::db::Database`，全部参数化（ABI 版本 2），日期占位符在 oracle、dameng 下是 `TO_DATE(?, ...)`。清理只删 `HTDAYSTORE` 中对应 `STOREMODE` 的 `LINKID`。
- `MemoryBackend`：进程内存，用于自检和离线试验。
- `ClickHouseBackend`：经 HTTP 接口，数据用 RowBinary 收发，见「历史数据存放位置」。

**时序数据库迁移要点**：新后端实现这三个操作和 `reconnect`。段的语义（段起点承接、变化点、分钟级每个时段都有点）已经在接口注释里写明，新后端必须让 `hisstore_query` 自检通过：同一套标准答案，查询结果与参考实现逐点、逐聚合按位一致。

## 查询语义

`arp::hisstore::HistoryQuery`，只通过 `HistoryBackend::readSegments` 读数据，与后端无关。语义是阶梯保持：每个点的值保持到下一个点。

- `valueAt(t)`：t 时刻之前（含 t）最后一个点，`found` 为假表示之前没有点。
- `rawRange(t1, t2)`：区间开头是 t1 时刻的值（时间记为 t1），之后是 (t1, t2) 内的变化点。与保持的状态相同的点不算变化，不输出。
- `energyDelta(t1, t2)`：遥脉表底在 (t1, t2] 上的增量（`EnergyDelta`）。规则按用户定的「表底回零或换表那段不计入并标出，不猜量程」：起点是 t1（含）之前最后一个可用读数（没有时用区间里第一个可用读数），相邻两个可用读数后者变小的那一段不计入，记进 `resets`（前后两个读数的时刻和值）；品质不可用的读数跳过。增量按不回零的各段分别相减再相加，没有回零时与两次读表底相减按位相同。终点含 t2（日电量是次日 0 时与当日 0 时表底之差），逐段累计，不把区间里的点都装进内存。内存里的点用同名的自由函数 `energyDelta(points, t1, t2)`。历史查询的累计、曲线的回零标记和累计、报表的电量单元格都用它。
- `buckets(keys, starts, toMs, sink, totals)`：按桶聚合。`bucketStarts(from, to, 分钟|整点|零点)` 给出按本机时间对齐的桶起点（第一个是 from；一天里时差不变时按步长直接算，有时差切换的那天逐分钟看本机时间，半小时的夏令时也对），也可以给任意严格升序的起点。每个桶 `BucketStats`：时间加权部分（最大、最小及时刻、时间加权平均、首、末、可用与不可用时长）与 `aggregatePoints` 在同一区间上按位相同；样本是桶起点的值和桶内变化点（同 `rawRange`），平均是它们的算术平均；累计——遥测是积分 ∑(v·Δt)（值·小时），遥脉是表底增量（同 `energyDelta`，读数时刻在 (起点, 终点] 的那几步归这个桶）；有效占比。`BucketStats::value` 按「平均、最大、最小、末值、累计、时间加权平均、有效占比」取值。逐段读（`streamSegments`）、逐点累计（`BucketAggregator`），内存里只有一段的点和一个桶的中间结果，桶算完就交给 `BucketSink`（返回假时停止，用于被新查询取代的查询）；`totals` 是整个区间的统计，同一遍算出。同一存储方式的多个登记一次读。内存里的点用 `aggregateBuckets(points, starts, toMs)`（曲线的包络、小时日统计）。
- 登记清单 `RegistrationList`（`registration_list.h`）：报表、历史查询、曲线查询共用的 `HTDAYSTORE` 读法（只要 `SIGTYPE` 1、3，按厂站、间隔、设备、点名、存储方式排，名称去首尾空白，结构用 `arp::acquire::HTDAYSTORE`）、厂站 → 间隔 → 设备 → 点的树（`tree()`，各层按第一次出现的先后）、按 ID 找、按信号找（分钟级和秒级都有时取分钟级）。
- `rawRanges(keys, t1, t2)`：多个登记（`SeriesKey`：`LINKID` 加存储方式）同一区间，每份与 `rawRange` 相同。同一存储方式的登记经 `streamSegments` 一次读。历史查询、曲线查询、报表预读都用它。
- `aggregate(t1, t2)`：只统计品质可用的时间（品质不是阻塞、非当前值、无效，且值不是 NaN）。最大、最小取值域上的值，时间是该值第一次出现的区间起点；平均是时间加权平均 ∑(v·Δt)/∑Δt；首是 t1 处的值；末是 t2 之前最后一段的值；`invalid` 返回不可用的区间（相邻的合并）。
- 边界：区间 [t1, t2) 与段边界无关。跨小时、跨日的区间正确，因为承接点保证只读前一段就够。

所有聚合都由同一个函数 `aggregatePoints` 算出，参考实现也按定义独立算一遍，两者必须按位一致。

## 查询放到工作线程

`arp::hisstore::QueryWorker`（`query_worker.h`）：界面线程交查询（`submit`，一个 `std::function`，在工作线程里拿到 `QueryContext`：历史后端、同一条连接上的配置库、`cancelled()`），工作线程跑完发 `finished(ticket, ok, error)`，接收方在界面线程时经事件循环送到，界面不卡。历史查询和曲线查询都用它。

- **自己的连接**：`useDatabase(界面线程的 Database)` 只记下连接配置（驱动库、主机、端口、库名、用户、口令环境变量名，不记口令），工作线程第一次跑查询时按它另开一条连接，在工作线程里开、用、关；查询失败后下一次重开，换了配置也重开。arp_db 的连接只能在打开它的线程里用；驱动的连接名是「驱动标记 + 驱动状态地址 + 进程内原子序号」，每个 `Database` 有自己的驱动状态、序号是原子加一，所以多个线程同时开也不重名（`hisstore_worker` 自检 4 个线程同时开）。工作线程按 `DatabaseConfig` 直接装载（`Database::loadFromConfig`），不写任何文件；配置里的驱动库取宿主实际装载的路径（`Database::libraryPath()`，宿主用 `loadFromIni(ini, 库目录)` 装载、`library` 是相对路径时也已按库目录解析成绝对路径），口令仍只在打开时从口令环境变量读。
- `useBackend(后端)`：直接用给定的后端（内存后端、自检），没有配置库；调用方保证查询期间不另外动它。
- **只留最新的**：交新查询时还没开始的旧查询作废（不跑、不发 `finished`）；正在跑的旧查询 `cancelled()` 变真，分桶查询的 `BucketSink` 看到后返回假就提前停下，跑完照样发 `finished`，调用方按 ticket 认出是旧的、丢掉。
- `wait(ticket)` + `lastResult(ticket)`：等某个查询跑完并同步取结果（自检、脚本用；界面线程里等就又卡了）。析构时作废全部查询，等正在跑的停下，关掉工作线程的连接。

## 清理

- 每天一次（启动时，以及本地日期变化时），进程调用 `purgeBefore`。
- 秒级：按 `--second-retention-days`，缺省 1095 天。分钟级：按 `--minute-retention-days`，缺省 0 不清理。
- 清理只删对应粒度的段；dbmaint 以后可以调同一个接口。

## 写库与退出

- 分钟级与秒级分别定时写库（`--flush-ms`、`--second-flush-ms`）。失败时先重连再写，仍失败就保留待写状态，内存里的数据不丢，下一次再写。
- 写库不停采样（`FlushPacer`，`flush_pacer.h`）：采样按固定周期（`--tick-ms`）进行，到了写库间隔只是开一轮，
  这一轮在两次采样之间的空闲时间里一批一批地写（秒级优先），估计下一批会超过下一次采样的时刻就停，下个周期接着写；
  每个周期至少写一批，保证写库跟得上。上一轮没写完时到了间隔，等它写完马上开下一轮。一轮里失败的批保留待写，
  这一轮结束时打一条告警。退出时仍一次写完。
  原来到了间隔一次写完，午夜那次（10 万点约 20 万行）写库期间不采样。实测（`arp_hisstore_perf_check --points 100000`，
  SQLite，10 万点 10 分钟跨午夜，周期 1000 毫秒，各跑两次）：

  | 项 | 改前（一次写完） | 改后（分摊） |
  | --- | --- | --- |
  | 一个周期（采样加写库）最长 | 9.4 秒（改前的程序：最长一次写库 11.0、9.9 秒） | 1.01 秒、0.99 秒 |
  | 超过周期、推迟下一次采样的周期 | 3 个，最多推迟 8.4 秒 | 3 个最多推迟 13 毫秒；0 个 |
  | 一轮分钟级写完用的周期数 | 1（期间不采样） | 最多 9、10 个 |
  | 每批（500 段）写库 | p50 34 毫秒，最长 114 毫秒 | p50 33、36 毫秒，最长 76、65 毫秒 |
  | 写的行数、按位核对 | 分钟级 301030 行、秒级 6000 行，通过 | 相同，通过 |
- 分钟级的日段只在第一次采样、或某个时段的值定下来时才待写；时段值定下后同一时段的采样不再重写这一行。周期 5 分钟、每分钟写一次时，写的行数约为原来的五分之一。
- 写库成批进行（每批 500 段，`HistoryBackend::writeSegments`），一批失败就整批保留待写，下次重写（写同一段是覆盖）。关系库后端一批一个事务（`arp::db::Transaction`，arp_db ABI 版本 3，四种库都支持，失败整批回滚）；旧驱动（ABI 版本 2）没有事务接口，逐段自动提交。
- 表名列名加引号，因为 `MAXVALUE` 在 MySQL 里是保留字：语句按标准 SQL 写双引号，数据库配置的 `driver` 是 `mysql` 时整句换成反引号（MySQL 缺省没开 `ANSI_QUOTES`，双引号是字符串）；sqlite、oracle、dameng 用双引号。语句里没有带双引号的字符串常量（日期格式在 `TO_DATE` 里用单引号），整句替换不会改到值。MySQL 方言按代码核对（本机没有 MySQL），SQLite 上回归通过。
- 写一段先按主键（LINKID、YMD）`UPDATE`，受影响 0 行再 `INSERT`：日段、秒级段在一天、一小时里反复改写，常见情况一条语句（原来先 `SELECT COUNT` 再写，两条）。驱动给不出受影响行数时退回先 `SELECT COUNT`。清理的删除行数取 `DELETE` 的受影响行数。
  SQLite 上实测（`arp_hisstore_perf_check --points 100000`，10 万点 10 分钟跨午夜，各跑两次）：整轮 33.0 秒，前后相同；分钟级写库合计 22.0 秒左右，前后相同；午夜那次最长写库 8.5、8.3 秒变为 7.5、7.4 秒。SQLite 在本机，写库时间主要花在 30 万行曲线 BLOB 的落盘上，语句条数不是瓶颈；省下的是网络库上每条语句一次往返和每条一次提交（稳定运行时改写为主，语句数减半）。
- 启动时读回当天的分钟级段和当前小时的秒级段，继续从那里记录，重启不会覆盖已写的部分。
- 退出（信号或 `--run-for-ms`）时先写完内存里的数据再退出。

## 已知限制

- `PEAKVALUE`、`VALLEYVALUE` 暂与 `MAXVALUE`、`MINVALUE` 相同，分时峰谷规则以后按报表需要补。
- 夏令时切换日的分钟级时段会错开一小时。本部署不跨夏令时。
- Oracle、达梦、MySQL 的参数化写库与读回未在本机验证，本机没有这些服务器。
- 读回的段不带 `energy` 标记（遥脉的整点表底与增量列只在写库时生成，查询只用时段值）。
- 历史查询对 `t1` 之前两段以外的值不回溯。

## 体积估算

- 分钟级：每点每天 288 个时段（5 分钟），每个值 8 字节，约 2.3 KB 加整点值，约 2.5 KB 每天每点。
- 秒级：变化点每个 4 + 8 + 4 = 16 字节。一个点一小时最多 3600 次变化，最坏约 58 KB 每小时每点，典型情况远小于此。

## 自检

```
arp_hisstore_check <arp_rtdbmng> <arp_hisstore> <arp_db_sqlite> <01_schema.sql> \
                   <synthetic_fixture.sql> <hisstore_fixture.sql>
arp_hisstore_query_check <arp_db_sqlite> <01_schema.sql> [<clickhouse/01_schema.sql>]
ctest -R hisstore
```

`hisstore_check` 单元核对曲线编码和日统计；再起 `arp_rtdbmng`，写遥测和遥脉断面，用加速时钟从 23:50 跑过午夜，核对分钟级统计与曲线、秒级变化点与整点统计、遥脉的整点表底与增量，重跑核对更新而不是插入，最后插入过期行并清理，核对只删过期的秒级行。

`hisstore_query_check` 用确定的伪随机序列生成标准答案（分钟级 3 天和 2 天含缺数，秒级 50 小时含长空档、重复值与品质无效段，遥脉表底 3 天含回零、换表与缺数），写入后端，逐点、逐聚合与参考实现比对（含表底增量与回零段、按桶聚合的逐桶与整个区间，多登记一次读时登记重复出现、没有数据的登记也在），分桶起点与按定义逐个找的结果比对（Linux 上用半小时夏令时的时区跑），核对共用登记清单（遥信过滤、名称去空白、树、按信号找），再验证清理。同一套测试跑关系库、内存和 ClickHouse 三个后端，并核对 `history.ini` 的读法。ClickHouse 后端的核对分两遍：本机对替身服务（`tests/fake_clickhouse.*`，核对 HTTP、RowBinary 和分块读取）跑一遍，不需要服务端；设了环境变量 `ARP_CLICKHOUSE_URL`（可选 `ARP_CLICKHOUSE_USER`）时再连真实的 ClickHouse，在临时库里用建表脚本建表，跑同一套核对，最后删库。临时库名带进程号和随机数，测试不用口令。CI 的 Linux 作业起 `clickhouse/clickhouse-server:24.8` 容器，设 `ARP_CLICKHOUSE_URL=http://127.0.0.1:8123`。

`hisstore_worker` 见上一节「查询放到工作线程」。

`hisstore_query_perf` 在 SQLite 文件库写合成数据（分钟级 N 个登记 D 天，登记 1 是有回零的表底；秒级 M 个登记 S 天），计时并核对快路径与逐个查询的结果按位一致。
