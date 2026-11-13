# arp_scada_run

进程内 SCADA 运行库。语言 C++11，只链接 Qt5::Core。内存行的字段名与 `db/ghlxagc-scada/source/oracle_structure.sql` 已有列一致。

- 遥信变位更新 `RTDIGITAL`，输出沿 `HTCOSLOG`、`HTSOELOG`
- 遥测越限使用 `RTANALOG` 里已经导出的限值列，输出沿 `HTBREAKLIMITLOG`
- 品质写入 `RTDIGITAL.STATUS` 与 `RTANALOG.STATUS`
- 遥控对 `RTCONTROL` 做选择、执行、撤销。超时把 `SYSINFOTABLE.OPERTIMEOUT` 的秒换算成毫秒，由 `QTimer` 或整数毫秒时钟结算；到时后再执行或撤销都不再下发

本目录被 `add_subdirectory` 接入时不再调用 `project()`。一次接线拓扑和独立控制过程表不在本库实现，进行中的遥控只留在进程内存里。

## arp_scada 进程

产品程序，附着实时库，消费遥测、遥信、SOE 队列，结果回写断面，事件入库，处理遥控。

- 命令：`arp_scada --instance <实例名> --db-config <ini> [--run-for-ms <ms>]`，另有 `--help`、`--version`。
- 启动顺序：附着实时库（最长等 20 秒）→ 连数据库 → 用 arp_config 装载点表和限值 → 从 HTLOCALID 与各事件表装入序号。全部完成后标准输出一行 `ARP_READY`。
- 断面回写：品质写 `STATUS`，只更新断面，不进队列，避免 scada 再消费自己写的数据。遥测、遥信队列每批取 256 条（`popYcBatch`、`popYxBatch`），一批的断面在一次加锁里回写（`updateYcImages`、`updateYxImages`）。
- 遥脉（RTPOWER 累计量）：前置用 `writeYm` 写断面并入队，scada 每轮取空遥脉队列（`popYmBatch`）。遥脉暂无运行库规则（越限、变位不适用），断面由前置写好，历史存储按断面采样。
- 点表：`ScadaConfigSource` 经 arp_config 的 `ConfigLoader` 读出 RTANALOG、RTDIGITAL、RTCONTROL，映射运行库用到的列。SYSINFOTABLE 还没进 arp_config，`OPERTIMEOUT` 暂用缺省 15 秒，待 L3 补齐。

### 事件到表列

| 运行库输出 | 表 | 列对应 |
| --- | --- | --- |
| 变位（HtCosLog） | HTCOSLOG | LOCALID、REMOTEID（写 0）、YXID、YXNAME、OLDVALUE、NEWVALUE、STARTTIME、MSEC、SITEID、BAYID、EQUIPID、FLAGACK。SITENAME、BAYNAME、EQUIPNAME 运行库不携带，留空 |
| SOE（HtSoeLog） | HTSOELOG | LOCALID、REMOTEID、YXID、YXNAME、VALUETYPE、EVENTNAME、STARTTIME、STARTMS、FLAGACK、SITEID、BAYID、EQUIPID |
| 越限（HtBreakLimitLog） | HTBREAKLIMITLOG | LOCALID、REMOTEID、SIGTYPE、SIGNALID、SIGNALNAME、BREAKLIMITTYPE、STARTTIME、ENDTIME、LIMITVALUE、BREAKVALUE、RECOVERD、FLAGACK、SITEID、BAYID、EQUIPID、RECOVERVALUE。RECOVERD 为 0 且 ENDTIME 为 0 时 ENDTIME 写 SQL NULL |
| 遥控（HtOperationLog） | HTOPERATIONLOG | LOCALID、REMOTEID、CTRLSIGID、CTRLSIGNAME、CTRLTYPE、OPERTYPE、OPERVALUE、STARTTIME、OPERATIONRESULT、FLAGACK |

### 时标与参数绑定

- 写库用 `arp_db` 的参数绑定（`execParams`），语句里的值都是 `?` 占位符，不拼接字符串。
- `DATETIME` 列绑定为文本，格式 `yyyy-MM-dd HH:mm:ss.zzz`，本地时间。毫秒保留在文本里。运行库的时标是 Unix 纪元毫秒，写入时按本地时区换算。
- 同时带毫秒列的表（HTCOSLOG 的 `MSEC`、HTSOELOG 的 `STARTMS`）另写整数毫秒，便于按毫秒筛选；HTBREAKLIMITLOG、HTOPERATIONLOG 没有毫秒列，只靠文本里的毫秒。
- L3 的数据库适配层按这个约定读写 DATETIME，若改成其他格式，需要同时改 `ScadaEventStore::dateTime`。

### 本地序号 HTLOCALID

HTLOCALID 的 COSID、SOEID、OVERLIMITID、OPERATIONID 分别是四类事件的最大 LOCALID。启动时取 HTLOCALID 与各事件表 `MAX(LOCALID)` 的较大者装入运行库，之后每批写库后 `UPDATE HTLOCALID` 推进。HTLOCALID 没有行时插入一行零值。

### 库断开

事件先进内存缓冲，按加入顺序执行。遇到第一条失败就停，失败的那条和后面的留在缓冲里，每秒重连一次，恢复后从断点继续。

缓冲同时落地到本机文件（`--spool-file`，缺省是数据库配置文件旁边的 `arp_scada_spool.json`）。写库前先落地，部分成功后重写，全部写完后删除。文件里除了语句，还有四个序号。进程被强制结束后，下次启动先读这个文件，把语句放回缓冲最前面，序号取文件与库的较大者，再照常写库。落地用 `QSaveFile`，写途中被杀，旧文件仍完整。

### 遥控约定

- 人机请求：经命令队列 `writeCommand` 进入，`CommandValue` 的字段为 CTRLSIGNALID、CONTROLTYPE、OPERTYPE（`oper_type`：0 分、1 合、2 急停）、SETTINGVALUE、controlStep（`control_phase`：1 选择、2 执行、3 撤销）。
- scada 经运行库状态机处理。通过的阶段写进遥控下行队列 `writeControlDown`，前置用 `popControlDown` 取走下发。
- 前置回执：`writeControlResult`，字段 CTRLSIGNALID、controlStep、resultCode（`control_result`：0 成功、1 拒绝、2 超时、3 未选择）、CURRENTTIMETAG。scada 取出后确认，写 HTOPERATIONLOG。
- 超时由运行库的 `poll` 结算，同样写 HTOPERATIONLOG。

### IEC 104 设点与步调节（control_type 4–7）

设点、步调节在 RTCONTROL 里配一行，CONTROLTYPE 取下表的值；选择、执行、撤销、超时、结果回写与遥控完全相同。
命令记录（`rtdb::CommandValue`）只用已有字段：

| CONTROLTYPE | ASDU | OPERTYPE | SETTINGVALUE |
| --- | --- | --- | --- |
| 4 `SetpointNormalized` | C_SE_NA_1(48) 归一化 | 一律 1（合） | [-1, 1 - 2^-15] |
| 5 `SetpointScaled` | C_SE_NB_1(49) 标度化 | 一律 1（合） | [-32768, 32767] 内的整数 |
| 6 `SetpointFloat` | C_SE_NC_1(50) 短浮点 | 一律 1（合） | 有限值，绝对值不超过 float 最大值 |
| 7 `RegulatingStep` | C_RC_NA_1(47) 步调节 | 1 升一档（RCS=2），0 降一档（RCS=1），2 急停（要 YKALLOWSTOP） | 不用 |

- 请求与 RTCONTROL 行之一是 4–7 时，两边 CONTROLTYPE 必须相同，否则「控制类型不一致」；请求不给类型（运行库内部调用，`ControlCommand::CONTROLTYPE = -1`）时按行处理。
- 设定值超出范围在选择时拒绝（「设定值超出范围」），不下发；执行带的值与选择时不同也拒绝（「设定值与选择时不一致」）。
- 设点、步调节不查位置遥信（NEEDCHECKSTATE 只管开关合分）。
- scada 把通过状态机的阶段原样写进遥控下行队列（CONTROLTYPE、OPERTYPE、SETTINGVALUE、controlStep 不改），前置按 CONTROLTYPE 选 ASDU，信息体地址用前置自己的绑定；选择对应 S/E=1，执行对应 S/E=0，撤销对应停止激活。
- 前置回执照旧写 `writeControlResult`（`control_result`），scada 确认后写 HTOPERATIONLOG，OPERVALUE 是设定值，CTRLTYPE 是 CONTROLTYPE。
- ARPSET（遥设表）的点还没有进 arp_config；在那之前，要下发的遥设点在 RTCONTROL 里各配一行。

### 变位未确认与确认

- 变位时 scada 把遥信断面的 `unacked` 置 1，记下这条变位在 HTCOSLOG 里的 LOCALID。`unacked` 是进程间字段，不是数据库列。
- 人机写确认队列 `writeAck`（`AckValue`：YXSIGNALID、CURRENTTIMETAG、ackPerson，确认人为 UTF-8，超过 63 字节截断）。scada 取出后清断面的 `unacked`，并把对应的 HTCOSLOG 行写成 `FLAGACK = 1`、`ACKPERSON` 为确认人。
- 没有对应未确认变位的确认只清断面标志，不写库。

### 越限状态回写

越限状态（RTANALOG.BREAKLIMIT）由运行库按死区维护，scada 把它回写到遥测断面的 `BREAKLIMIT` 字段。这是进程间字段，不是数据库列。
- 操作员身份与条件检查：当前按已核对处理（`operatorChecked`、`supervisorChecked` 置真）。人机接入后改为真实核对。

### 自检

`arp_scada_process_check`（ctest `scada_process`）：用临时 SQLite 库（`01_schema.sql` 与 `synthetic_fixture.sql`，全部合成数据），起 `arp_rtdbmng` 与 `arp_scada`。核对：遥信变位、SOE、越限进库的行和列值；遥控选择、执行下行；前置回执后的 HTOPERATIONLOG；HTLOCALID 与事件表序号一致且无断号；库被独占锁住时事件留在缓冲，放锁后补写，无重复、无断号。

### 性能基准

`arp_scada_perf_check`（ctest `scada_perf`，短模式 2000 点、2 秒）：

- 运行库：系统时钟下装载 N 个遥测、N/10 个遥信（十分之一配长期不变告警）的耗时；每次 `applyAnalog`、`applyDigital`、`poll` 的耗时分位数与吞吐。
- 整个进程（给出 `--host`、`--scada`、`--driver`、`--schema` 时）：临时 SQLite 库里生成 N 个遥测、N/10 个遥信和 10 个探针遥测，起 `arp_rtdbmng` 与 `arp_scada`，本进程按每秒 N 条写遥测，量 scada 启动耗时、前置被拒条数、队列深度、探针越限从写入到断面 `BREAKLIMIT` 的端到端时延、scada CPU 占用；核对断面最后值、探针、HTBREAKLIMITLOG 行数。
- 完整规模：`--points 100000`（厂站 10 万测点、秒级变化）。
