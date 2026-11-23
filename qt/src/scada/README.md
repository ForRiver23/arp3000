# arp_scada_run

进程内 SCADA 运行库。语言 C++11，只链接 Qt5::Core。内存行的字段名与 `db/ghlxagc-scada/source/oracle_structure.sql` 已有列一致。

- 遥信变位更新 `RTDIGITAL`，输出沿 `HTCOSLOG`、`HTSOELOG`
- 遥测越限使用 `RTANALOG` 里已经导出的限值列，输出沿 `HTBREAKLIMITLOG`
- 品质写入 `RTDIGITAL.STATUS` 与 `RTANALOG.STATUS`
- 遥控对 `RTCONTROL` 做选择、执行、撤销。超时把 `SYSINFOTABLE.OPERTIMEOUT` 的秒换算成毫秒，由 `QTimer` 或整数毫秒时钟结算；到时后再执行或撤销都不再下发

本目录被 `add_subdirectory` 接入时不再调用 `project()`。一次接线拓扑和独立控制过程表不在本库实现，进行中的遥控只留在进程内存里。

## arp_scada 进程

产品程序，附着实时库，消费遥测、遥信、SOE 队列，结果回写断面，事件入库，处理遥控。

- 命令：`arp_scada --instance <实例名> --db-config <ini> [--local-config <ini>] [--spool-file <file>] [--run-for-ms <ms>]`，另有 `--help`、`--version`。
- 启动顺序：附着实时库（最长等 20 秒）→ 连数据库 → 用 arp_config 装载点表和限值 → 按断面接续运行状态和未确认标志（下面「启动与升主时的接续」）→ 从 HTLOCALID 与各事件表装入序号。全部完成后标准输出一行 `ARP_READY`。
- 断面回写：品质写 `STATUS`，只更新断面，不进队列，避免 scada 再消费自己写的数据。遥测、遥信队列每批取 256 条（`popYcBatch`、`popYxBatch`），一批的断面在一次加锁里回写（`updateYcImages`、`updateYxImages`）。
- 遥脉（RTPOWER 累计量）：前置用 `writeYm` 写断面并入队，scada 每轮取空遥脉队列（`popYmBatch`）。遥脉暂无运行库规则（越限、变位不适用），断面由前置写好，历史存储按断面采样。
- 点表：`ScadaConfigSource` 经 arp_config 的 `ConfigLoader` 读出 RTANALOG、RTDIGITAL、RTCONTROL，映射运行库用到的列。SYSINFOTABLE 还没进 arp_config，`OPERTIMEOUT` 暂用缺省 15 秒，待 L3 补齐。运行中改库后原地重装，见下面「在线改配置」。

### 启动与升主时的接续

- 启动、升主、重装时新加的点，运行库的值、品质、越限状态（`BREAKLIMIT`）和未确认标志（`unacked`）取实时库断面上的当前值，不取 RTANALOG、RTDIGITAL 里导出的旧值。否则重启后同一越限会按旧值重新出记录或恢复，未确认的变位会被下一次刷新清掉。升主时未确认标志也保留。
- 断面品质有效的点连时标一起接过来，按「见过」处理：之后真实的变化照常出变位、越限，所以重启后第一次变位照常记。断面品质无效的（冷启动时前置在通讯建立前置的无效，值是旧值或 0）不接时标，头一个现场值只接收、不出变位，免得冷启动把每个合位开关记成一次 0 到 1 的变位。
- 启动时（在上面接续之后）补回未确认标志（`restoreUnacked`）：后台全部重启过、段是新建的时，断面上没有未确认标志。库里 HTCOSLOG 中本机（`REMOTEID = 0`）、`FLAGACK` 为 0 或空的行所在的遥信点（与确认时的口径相同），运行库记为未确认；断面上已有这个点就当场置标志，还没有的，前置的头一个值进来时写上。已经确认的（`FLAGACK = 1`）不补。之后的确认仍按点号清库里所有未确认的行。手动置数、封锁在启动时从本机文件恢复，不在这里处理。

### 在线改配置

- 每轮（备机也是）先看实时库段头的配置代数（`configStamp()`），变了才查库：`ConfigWatch` 读出两个版本之间改过的表，与 `ScadaConfigSource::tables()`（RTANALOG、RTDIGITAL、RTCONTROL、SYSINFOTABLE、CFGWFRULE、CFGWFRULEWARNINGTYPE）有交集才重装，没有交集的记为已看过。判断的细节见 `arp/operate/config_watch.h`，段头与宿主 `arp_rtdbmng` 的版本轮询见 qt/src/rtdb/README.md「配置版本与现场数据心跳」。
- 重装（`ScadaConfigSource::reload`）在运行库里原地换配置（`ScadaRuntime::reconfigureAnalog`、`reconfigureDigital`、`reconfigureControl`，删除用 `removeAnalog`、`removeDigital`、`removeControl`）：已有的点和遥控保留值、品质、越限状态、定时器、延迟事件和遥控会话；新加的点按上面的接续取值；库里删了的点删掉；系统参数换新。限值改了的点运行库当场按新限值判，越限或恢复的记录由下一次 poll 给出，断面的 `BREAKLIMIT` 随之同步（`syncLimitImages`），不等下一个现场值。五防规则同时重新装入。
- 读库失败时运行库不动，标准错误说明原因，保留旧配置；之后等下一次配置版本变化再试。
- 成功后标准输出一行 `arp_scada configuration reloaded (<改了哪些表>): analog +a -b, digital +c -d, control -e`（+ 是新加的点数，- 是删掉的点数）。

### 事件到表列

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
- 来源（rtdb 布局 13）：命令带 `source`、`sourcePort`、`sourceChannel`、`sourceName`，字段见 qt/src/rtdb/README.md「遥控命令里的来源字段」；`source` 为 0 按本站人机处理。
- 远方/就地（用户 2026-11-17 定）：启动时从 SYSINFOTABLE 第一行读两个系统参数（空值按 0）：`REMOTELOCALLOCK` 是远方/就地闭锁，非 0 投入；`REMOTELOCALYXID` 是位置信号的遥信号。闭锁退出时都不拦。投入时按位置信号判：合（1）为远方，只收调度来的，本站人机和操作票拒「远方位置，本站不能操作」；分（0）为就地，只收本站的，调度来的拒「就地位置，调度不能操作」；位置不明（没配信号、断面没有这个点、品质无效或非当前、值不是 0 或 1）一律拒「远方/就地位置不明」。人工置数、封锁的值照用（位置信号可以是人机上置数的虚遥信）。遥控、遥调、设点、急停都按这条，选择和执行都检查。合为远方这个取值约定待现场确认，只在 `runtime.cpp` 的 `remoteLocalPosition` 一处换算。
- 同一来源：执行、撤销要与选择同一类来源（调度的还要同一调度通道；本站不区分工作站），否则拒「来源与选择时不一致」。
- 发令来源写 HTOPERATIONLOG.ORIGSTATION：调度的写「调度：通道名」（没有名字时「调度通道 N」）；本站人机写「本站人机」，操作票写「操作票」，有工作站名时后面括注，如「本站人机（工作站名）」。
- scada 经运行库状态机处理。通过的阶段写进遥控下行队列 `writeControlDown`，前置用 `popControlDown` 取走下发。
- 前置回执：`writeControlResult`，字段 CTRLSIGNALID、controlStep、resultCode（`control_result`：0 成功、1 拒绝、2 超时、3 未选择）、CURRENTTIMETAG。scada 取出后按阶段处理：
  执行的回执确认这次遥控，写 HTOPERATIONLOG（执行成功、装置拒绝）；选择的回执成功时不另记（请求时已记「选择成功」），
  失败时结束会话、记「装置拒绝选择」；撤销的回执不另记。原来选择、撤销的回执都会多记一行「未执行」，已去掉。
- 超时由运行库的 `poll` 结算，同样写 HTOPERATIONLOG。
- 遥控结论给人机（rtdb 布局 11）：scada 把每条遥控请求的结论写进结果队列（`source` 为 `ControlResultSourceScada`，
  带命令里的票号、项号和请求编号（布局 12，装置回执、超时的结论带会话的请求编号），`reason` 是 OPERATIONRESULT 的文字），人机和操作票用只读游标 `readControlResultSince` 读，
  读法见 qt/src/rtdb/README.md「遥控结果给人机」。被拒（含会话超时、下行队列满）立即给；撤销立即给；选择、执行下发了的
  等前置回执再给（选择回执成功给「选择成功」，执行回执给执行成功或装置拒绝）；运行库结算的超时给超时结论。
  scada 自己取到这些记录时跳过。
- 五防与操作人（rtdb 布局 10 起命令记录里的 `wfResult`、`wfRuleId`、`operatorName`、`supervisorName`、`ticketId`、`ticketItem`，
  字段与客户端的填法见 qt/src/rtdb/README.md）：
  - HTOPERATIONLOG 的 OPERATORNAME、SUPERVISORNAME 取命令里的人名（没带时为 SQL NULL）；票内遥控（`ticketId` 非 0）在
    OPERATIONMSG 记「操作票 票号 第 项号 项」（表里没有票号列）。前置回执、超时的记录取最近一次选择或执行带来的人名与票号。
  - 放行按命令里的五防结果判（切换提交起；之前按「五防通过」放行）：
    - 统一规则（用户 2026-11-14 定，客户端、前置、scada 一致）。scada 启动时从 SYSINFOTABLE 第一行读是否有五防
      ISWFEXIST 与五防闭锁 WFLOCK（空值按 0）：
      - ISWFEXIST 为 0，或该遥控 RTCONTROL.NEEDWFCHECK 为 0：不查五防，放行，记录不额外写。
      - WFLOCK 是总开关。退出时都不拦，只把五防结果照实记进 OPERATIONMSG：不通过记「五防不通过（违反五防规则 N：提示），
        五防闭锁已退出，未拦」，不可用记「五防不可用，五防闭锁已退出，未拦」，通过与未经五防不额外写。
      - 投入时选择、执行按 `wfResult`：

      | wfResult | 结果 |
      | --- | --- |
      | 1 通过 | 放行 |
      | 3 不可用 | RTCONTROL.WFINVALIDYK 非 0（五防不可用时仍允许该遥控）时放行，OPERATIONMSG 记「五防不可用，按设置允许」；为 0 时拒「五防不可用」 |
      | 2 不通过 | 拒「五防不通过」，OPERATIONMSG 记「违反五防规则 规则号：提示」 |
      | 0 未经五防 | 拒「未经五防」 |
      | 其他 | 拒「五防结果无效」 |

      被拒的不下发；票内遥控在 OPERATIONMSG 后面接上票号。原来 WFLOCK 投入时所有遥控都拒绝（「五防闭锁」），
      NEEDWFCHECK 的遥控另有一套判法，现在都按上面的规则，一处判断（运行库 `wfVerdict`）。
    - 提示（CFGWFRULEWARNINGTYPE.WARNINGINFO）没有固定的对应列，按 arp_wf 的约定（`wf_convention.h`）由规则求值得出：
      scada 启动时用 arp_wf 的 `WfConfigLoader` 装五防配置，拒绝时对当前断面把这条规则再求一次（`src/wf_rule_hint.h`），
      不满足且给了提示编码时取对应的 WARNINGINFO；规则找不到、现在已满足、状态不明、规则有误或没有提示时只记规则号。
    - 操作人、监护人仍按人机已核对处理。SYSINFOTABLE 的其余列（OPERTIMEOUT 等）仍用运行库的缺省值。
    - 调度经 104 转发的遥控也经五防（用户确认）：前置的转发通道先校验再填 `wfResult`（协议分道），scada 同样按上表判。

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
- 人机写确认队列 `writeAck`（`AckValue`：YXSIGNALID、CURRENTTIMETAG、ackPerson，确认人为 UTF-8，超过 63 字节截断）。scada 取出后清断面的 `unacked`，并把该点**所有**未确认的 HTCOSLOG 行（`FLAGACK` 为 0 或空，`REMOTEID = 0`）写成 `FLAGACK = 1`、`ACKPERSON` 为确认人。
- 按点而不是按内存里记的某一行确认：主备切换后新主机、备机都按同一规则确认，两边库里的结果一致。

### 人工置数与封锁（调试、对点用）

- 人机经实时库下发：`writeManual(ManualCommand)`，字段见 `arp/rtdb/rtdb_mng.h`：`action`（1 置数、2 取消置数、
  3 封锁、4 解除封锁）、`pointType`（1 遥测、2 遥信、3 遥脉）、`pointId`、`value`（置数值；遥信是 0 到 3 的整数）、
  `CURRENTTIMETAG`（0 表示取执行时刻）、`operatorName`（UTF-8）。scada 每轮先执行人工命令，再处理四遥队列。
- 执行（`ManualOverrides`，`include/arp/scada/manual_overrides.h`，运行库里，只链接 Qt5::Core）：
  - 置数：断面写人工值，品质只留 Substituted（0x20），断面槽的人工状态置 1；已置数的点再置数改为新值。
  - 封锁：冻结当前值与时标，品质加 Blocked（0x10），人工状态置 2。点没有实时值时拒绝。
  - 置数与封锁互斥（封锁中的点先解除才能置数，反之亦然）。
  - 人工期间前置照常写入：实时库照常入队但不改断面；scada 出队时只记下最近现场值，不交给运行库，SOE 也不处理。
  - 取消置数、解除封锁：恢复人工期间最近的现场值与品质；没收到过现场值时恢复进入人工状态前的断面（去掉人工品质位）；
    点原来不在断面里时值不变、品质 Invalid。恢复的值交给运行库，断面取运行库的结果：现场在人工期间真的变了，
    照常出变位、越限（封锁期间的变位在解除时出 COS）。
  - 遥测、遥信只认点表里有的点（「信号不存在」）；遥脉还没进运行库，按实时库处理。
  - 断面写不进（点数到上限）或队列满时，标准错误打一句实时库容量提示，同一种问题每分钟最多一条，见 `qt/src/rtdb/README.md`「容量」。
- HTOPERATIONLOG：每条命令（含被拒绝的）写一行。`CTRLSIGID` 点号，`CTRLSIGNAME` 点名（遥测 YCSIGNALNAME、
  遥信 YXSIGNALNAME，遥脉为空），`CTRLTYPE` 是 100 加点表类型（101 遥测、102 遥信、103 遥脉，与遥控的 0 到 7 不重叠），
  `OPERTYPE` 是动作，`OPERVALUE` 是操作后断面上的值（被拒绝时是命令里的值），`STARTTIME` 操作时刻，`OPERATORNAME` 操作人，
  `OPERATIONMSG` 记操作前断面上的值（「旧值 12.5」，原来没有时「原来没有实时值」），`OPERATIONRESULT` 是「成功」或拒绝原因，
  重启后自动取消时是「重启后取消」（没有操作人）。序号列为 `HTOPERATIONLOG.LOCALID`，与遥控共用 `HTLOCALID.OPERATIONID`。CTRLTYPE 的取值 NS3000 原来怎么记未知，**待现场确认**。
- 本机配置（库里没有对应的列）：`arp_scada --local-config <ini>`，`[manual]` 节：

  | 键 | 缺省 | 含义 |
  | --- | --- | --- |
  | `alarm` | `false` | 置数是否产生变位、SOE、越限告警。为 `true` 时置数值按好品质交给运行库，事件名（YXNAME、SIGNALNAME）前加「【置数】」（全角方括号，与人机分道约定）；断面品质仍是 Substituted |
  | `keep` | `true` | scada 重启后是否保持置数、封锁。保持时启动后把记录里的点重新写成人工值；不保持时启动后逐个取消、解除并各记一条 |
  | `file` | 数据库配置文件旁边的 `arp_scada_manual.json` | 全部人工点的本机记录 |

  主备切换后是否保持，随事件与状态双机同步（性能分道 ②）一起做；转发调度时是否带置数标识（IEC 104 的 SB 位）由协议分道
  按调度通道配置，本模块只保证品质位（Substituted、Blocked）原样进断面。
- 查询全部置数、封锁的点：实时库 `readManualPoints(类型, &ids, &states)`（遍历断面槽表）与 `manualState`，
  值和品质照常 `readYc` 等读；操作人、开始时刻、最近现场值在本机记录（JSON，`points` 数组：`type`、`id`、`state`、
  `image`、`original`、`field`、`start`、`operator`）。本机记录在人工点变化时立即重写（只有现场值变时隔 5 秒），没有人工点时删除。
  启动时断面上有人工状态、记录里却没有的点（记录丢了）去掉人工品质位并释放。
- 自检：`scada_run`（`ManualOverrides` 单元）、`scada_process` 第 7 项（端到端：置数不被现场覆盖、缺省不出告警、
  取消恢复；封锁冻结、解除后出 COS；拒绝也记录；scada 被强制结束再起时保持，期间的现场值在取消后恢复；
  `keep=false` 启动后自动取消；`alarm=true` 置数越限出带标记的越限告警）。

### 节点角色（主备）

scada 每轮读实时库段头的节点角色（`nodeRole()`，主备节点按判定结果写）：
- 0 未定：没有主备节点，单机照常工作。1 主：照常工作。
- 2 备：只取空遥测、遥信、SOE、遥脉、命令、遥控回执、人工命令队列，不交给运行库、不产生事件、不执行遥控与人工命令
  （本机人机的请求由主备节点转给主机）；确认照常处理，本机库里该点未确认的变位行写成已确认。断面与事件由主机经主备节点同步过来。
- 由 2 变成 1（备升主）：按断面（主机同步过来的值）重置运行库里每个遥测、遥信的值与品质，之后的现场值按真实变化出事件；
  断面上处于人工状态、本机没有记录的点补记录（之后可以取消、解除）；事件序号按库里（同步过来的行）与内存的较大者重新装，接着编号。
- 进程启动时角色已是 2 的，直接按备机工作。

## arp_rtcalc 实时计算进程

产品程序，对应 NS3000 的 cal_analysis：arp_calc 的引擎（Lua 5.4 沙箱，`qt/src/calc`，报表分道的库，本分道只用不改）
接实时库，按周期求计算量，结果写回计算点。

- 命令：`arp_rtcalc --instance <实例名> --db-config <ini> [--period-ms <毫秒，缺省 1000>]
  [--memory-mb <计算引擎内存上限，缺省 256>] [--expression-syntax lua|ns3000] [--run-for-ms <ms>]`，另有 `--help`、`--version`。
  编译好的计算量常驻引擎，10 万个简单表达式约 58 MB；装载时用到上限的四分之三就停下，余下的行报告为没有登记。
  退出码：0 正常；1 参数错；2 附着实时库失败；3 连不上库；4 装载失败或引擎建不起来。
- 启动：附着实时库（最长等 30 秒）→ 连库读配置后关掉连接 → 打印 `loaded functions=… calculations=… targets=… skipped=… memoryKb=…`
  与 `ARP_READY`。没登记的行在标准错误逐行说明原因（`skipped …`）。在线改库：段头配置版本变了、改的表有 FUNCTABLE、RTCALCULATION、RTANALOG、RTDIGITAL 或 RTPOWER 时，另开一个数据库连接读配置，建一个新的计算器，预热后换下旧的（旧的累计的轮数、写入数、写失败数并入退出统计，计算器本身换掉不影响 scada）。库连不上时每 5 秒再连。装载失败时保留旧的，标准错误说明。成功后标准输出 `arp_rtcalc configuration reloaded (<改了哪些表>): calculations=… targets=…`。备机上也跟着重装。配置的表是 FUNCTABLE、RTCALCULATION、RTANALOG、RTDIGITAL、RTPOWER（`CalcConfigSource::tables()`）。
- 配置（`src/calc_config_source.h`，只读下面的列，不读写中间码列，不新造列）：

  | 表 | 列 | 用法 |
  | --- | --- | --- |
  | FUNCTABLE | NAME、EXPRESSION | 公共函数，`EXPRESSION` 是 Lua 函数定义，按 `NAME` 登记，各计算量可调用 |
  | RTCALCULATION | CALCID、EXPRESSION | 计算量：Lua 表达式或带 `return` 的语句块。编号为空、不大于 0、重复（保留前一行）、编译不过的跳过 |
  | RTANALOG、RTDIGITAL、RTPOWER | CALCID（大于 0） | 结果写回的点：点的 CALCID 等于哪个计算量，就写哪个计算量的结果；一个计算量可以写多个点 |

  arp_config 还没有 FUNCTABLE、RTCALCULATION 的装载接口，这里先用参数化查询直接读（标识符不加引号，与 arp_config 相同）。
- 表达式写法（`src/expression_syntax.h`）：缺省 `lua`，原文直接交给引擎。`ns3000` 是 NS3000 原写法的转换挂接点：
  转换规则等现场样例，现在每一行都报告并跳过（进程照常就绪）。样例到了只改 `expression_syntax.cpp` 的 `ns3000ToLua`。
- 每一轮（`src/calc_runner.h`）：
  - 取点：`yc`、`yx`、`ym` 读断面，品质带 Blocked、NonTopical、Invalid 时脚本拿到缺数；`calc(号)` 取计算量的结果，
    这一轮算过的取这一轮的，还没算到的取上一轮的（缺数、错误按品质无效给出）。
  - 顺序：按 CALCID 升序起步；计算量读到这一轮还没算到的 `calc(号)` 时记下依赖，下一轮起按依赖重排（被依赖的先算），
    之后同一轮就能拿到新值。成环时按 CALCID 顺序，环里取上一轮的值（引用自己就是取自己上一轮的值）。
  - 写回：和前置一样走 `writeYc`、`writeYx`、`writeYm`（写断面并入队，arp_scada 照常判越限、变位、写库），时标是这一轮的时刻，
    品质 0。缺数、错误写成品质无效（Invalid，值取断面上原来的值）；遥信结果必须是 0 到 3 的整数，否则也按品质无效。
    值和品质与上次写的相同就不写；写不进（队列满）的下一轮再写。写不进时同样在标准错误提示实时库容量（告警限频同上）。
- 节点角色：段头角色为备（2）时不算不写（断面由主机同步过来）；由备变主时下一轮把每个计算点都写一次。
- 预热（`CalcRunner::prime`）：启动、由备变主、重装换上新计算器之后各做一次。每个计算量的上一轮结果取它第一个目标点的断面值（主机同步过来的也是），再空算一轮记下 `calc()` 的依赖和顺序，结果不写、不计入轮数。这样引用后面计算量或引用自己的计算量，头一轮不会因为读到还没算的值而把目标点写成品质无效。
- 退出时打印 `arp_rtcalc stopped cycles=… cycleUsAvg=… cycleUsMax=… writes=… writeFailures=… reorders=…`。
- 没做的：RTSCRIPTEXPRESSINFO 的脚本（SCRIPTTYPE 的含义与执行时机未知，没接）；RTCALCULATION 的 SIGNALTYPE、SIGNALID
  （模型注释为「参与计算的信号」，取值未知，写回目标改用点表的 CALCID 列）；计算结果的品质只分好与无效，不继承输入的
  Substituted 等标志。这几项要现场样例确认。

### 实测（4 核，本机回环，SQLite，`arp_scada_calc_check`，计算周期 100 毫秒）

| 项 | 数 |
| --- | --- |
| 前置写入遥测到两级计算点（`TWICE(calc(10))`）更新，写入时刻相对周期随机，20 次 | p50 约 50 毫秒，最大约 90 毫秒（不超过一个周期） |
| 6 个计算量（含函数、遥信、遥脉、除数为零）一轮 | 平均 64–70 微秒，最长约 0.1 毫秒 |
| 1 万个计算点（`--extra 10000`，每个 `ADD(MUL(yc(1), k), yc(2))`），输入变化时一轮全部重写 | 平均 19.5 毫秒，最长 30 毫秒（约 2 微秒一个，含写回入队） |
| 10 万个计算点（`--extra 100000`），同上 | 装载不到 1 秒、引擎内存 58 MB；一轮平均 193 毫秒、最长 281 毫秒（超过 100 毫秒周期，一轮接一轮）；前置写入到两级计算点 p50 149 毫秒、最长 216 毫秒；产品缺省周期 1000 毫秒时约占一个核的 20% |

### 越限状态回写

越限状态（RTANALOG.BREAKLIMIT）由运行库按死区维护，scada 把它回写到遥测断面的 `BREAKLIMIT` 字段。这是进程间字段，不是数据库列。
- 操作员身份与条件检查：当前按已核对处理（`operatorChecked`、`supervisorChecked` 置真）。人机接入后改为真实核对。

### 自检

`arp_scada_process_check`（ctest `scada_process`）：用临时 SQLite 库（`01_schema.sql` 与 `synthetic_fixture.sql`，全部合成数据），起 `arp_rtdbmng` 与 `arp_scada`。另有两个场景：重启（限值状态、未确认标志从断面接着走，重启后同一越限区间不重复记，重启后第一次变位照常记；断面的未确认标志被清掉（模拟新段）后重启，标志从库里未确认的变位记录补回）；在线改配置（改库调高遥测限值、加一个遥测点，运行中限值调高的点当场按新限值恢复，新点照常判越限，遥信的运行状态保留）。核对：遥信变位、SOE、越限进库的行和列值；遥控选择、执行下行；前置回执后的 HTOPERATIONLOG；HTLOCALID 与事件表序号一致且无断号；库被独占锁住时事件留在缓冲，放锁后补写，无重复、无断号。

`arp_scada_calc_check`（ctest `scada_calc`）：同样的临时库里加一个函数、6 个计算量和计算点，起 `arp_rtdbmng`、`arp_scada`、`arp_rtcalc`（实例名带进程号和随机后缀）。核对：装载报告（写错的计算量、没有计算量的点跳过）；遥测、遥信、遥脉三种目标按表达式更新；`calc()` 引用编号更大的计算量时重排一次，之后与被引用的同一轮算出（时标相同）；除数为零、输入品质无效时计算点品质无效；计算出的遥信经 scada 出 HTCOSLOG；段头角色为备时不算，回到单机后接着算；`--expression-syntax ns3000` 时全部跳过、照常就绪退出；三个进程正常退出。`--extra n` 加 n 个计算点量一轮的耗时。另有两个场景：重启（头一轮引用编号更大的计算量的目标点不写成品质无效）；在线改配置（改一个计算量的表达式、宿主写入新版本，运行中新表达式生效，换计算器前后引用后面计算量的点不写成品质无效）。

### 性能基准

`arp_scada_perf_check`（ctest `scada_perf`，短模式 2000 点、2 秒）：

- 运行库：系统时钟下装载 N 个遥测、N/10 个遥信（十分之一配长期不变告警）的耗时；每次 `applyAnalog`、`applyDigital`、`poll` 的耗时分位数与吞吐。
- 整个进程（给出 `--host`、`--scada`、`--driver`、`--schema` 时）：临时 SQLite 库里生成 N 个遥测、N/10 个遥信和 10 个探针遥测，起 `arp_rtdbmng` 与 `arp_scada`，本进程按每秒 N 条写遥测，量 scada 启动耗时、前置被拒条数、队列深度、探针越限从写入到断面 `BREAKLIMIT` 的端到端时延、scada CPU 占用；核对断面最后值、探针、HTBREAKLIMITLOG 行数。
- 完整规模：`--points 100000`（厂站 10 万测点、秒级变化）。
