# standby 主备

## 用途

主备角色判定（`StandbyMachine`）接在 netbus 真实传输上。两个节点各是一个进程，各有一个实时库段。
判定规则沿用模块内已有的 `StandbyMachine`：心跳超时、网卡状态、主备偏好（`DEFAULTMAINSERVER`、`HOSTSLAVEPROP`）、双网裁决。
本模块不改判定规则。

## 目标与目录

| 目标 | 类别 | ctest 名 | 说明 |
| --- | --- | --- | --- |
| `arp_standby_core` | 库 | | 主备判定（只依赖 Qt5::Core）；2026-11-17 由 `arp_standby` 改名，名字让给产品程序 |
| `arp_standby_pair` | 库 | | 主备节点：netbus 心跳、断面同步、改库同步与落库、事件与状态同步、只读状态文件 |
| `arp_standby` | 产品程序 | | 主备节点进程，见下节「产品程序」 |
| `arp_standby_product_check` | 自检 | `standby_product` | 产品程序端到端：本机回环的不同地址扮两台机器，地址、主备偏好、点号都从各自的临时库读；就绪、RTNODEINFO 一主一备、断面按点表同步、SIGTERM 正常退出 |
| `arp_standby_selftest_check` | 自检 | `standby_selftest` | 判定规则的单元自检 |
| `arp_standby_pair_check` | 自检 | `standby_pair` | 两个节点子进程 + 本进程控制：选主、杀主、恢复、单断、同步滞后、改库同步（追平、核对、落库、重启装回、运行中装入组态工具经统一入口写的版本） |
| `arp_standby_sync_check` | 自检与测量 | `standby_sync` | 断面同步：负载下的滞后与带宽、双网去重、丢帧重发、两边整表一致。完整规模 `--points 100000` |
| `arp_standby_events_check` | 自检与测量 | `standby_events` | 事件与状态同步：每台起 arp_rtdbmng、节点（`--attach`）、arp_scada；事件复制、备机确认与置数转主机、备机遥控的结论回备机、杀主机后备机升主、原主机恢复 |

## 产品程序 arp_standby（2026-11-17）

```
arp_standby --instance <实时库实例> --name <本机节点名> --db-config <ini>
            [--peer-name <对端节点名>] [--port-a <端口>] [--port-b <端口>] [--status-file <文件>] [--bus-name <名字>]
```

- 附着 `arp_rtdbmng` 建好的实时库段（与 scada 共用），由 `arp_launcher` 在 `arp_rtdbmng` 之后拉起，就绪打印 `ARP_READY`。
- 节点参数只从配置库读（`src/node_config.h`），现场的地址不进仓库和配置样例：
  - 本机、对端：`RTNODEINFO` 按 `NODENAME`；不给 `--peer-name` 时取与本机 `NODETYPE` 相同的另一行（不止一行时要指定）。
  - 地址：`NODEIP1` 是 A 网、`NODEIP2` 是 B 网（**待现场确认**）；两台都配了 `NODEIP2` 才走双网，否则只走 A 网（`kNetLayoutSingleA`）。
  - 主备偏好：两行的 `HOSTSLAVEPROP`；主机偏好的节点名：`SYSINFOTABLE.DEFAULTMAINSERVER`。
  - 断面同步的点号：`RTANALOG`、`RTDIGITAL`、`RTPOWER` 的全部点号（自检的 `--points` 只给自检用）。
- 端口：两台节点同一个端口号，TCP 与 UDP 共用，缺省 A 网 31810、B 网 31811，现场可改。
- SIGTERM、SIGINT 时主循环正常收尾（段头角色写 0、关库），不被直接杀掉。
- 读不到节点配置（库连不上、节点表里没有本机）时退出码 1，由 `arp_launcher` 退避重启。

## 节点与报文

- 心跳：每 200 毫秒经 TCP 总线发一条 `HB <角色> <网卡A> <网卡B>`。两个平面各发一份，接收端去重。
- 网卡状态只看本机网卡，不看对端是否可达。对端死掉时本机平面也会断，那不是本机网卡故障。
- 对端心跳超过 1000 毫秒未到，判对端节点故障。
- 断面同步：变化量增量 + 分片周期全量校核（`src/image_sync.h`），见下节。

## 断面同步

- 主机每 100 毫秒按 ID 成批读本机实时库的遥测、遥信、遥脉断面（每批 1024 点一次加锁），与上次发出的
  影子比较，变了的点编进增量帧（ID、时标差值变长编码，值 8 字节，每条约 13 字节）。每帧不超过 56000 字节，
  装满就发，10 万点全变时约 30 帧。
- 主机每 100 毫秒另发一片校核帧：一个断面表里连续 2000 个点的影子（已发出的值），轮转覆盖全部点。
  备机应用前与本机断面比较，不一致记为「校正」并以主机为准改正；正常运行时为 0。
- 增量帧与校核帧共用帧序号（每个主机进程一个随机纪元，序号从 1 起），先进主机的重发缓冲（最多 1024 帧）再发。
  备机按序号顺序应用，乱序的先缓存；每 100 毫秒回确认（已应用到的序号），主机据此清缓冲。
  缺号持续 300 毫秒（A、B 两条连接短时乱序是正常的）就请求重发缺的那一段 `[from, to)`。
  缓冲里已经没有，或备机看到新纪元（主机重启、切换），主机回「跳到」并把影子作废，下一次扫描把全部点重发一遍。
- 双网：每帧经 A、B 两个平面各发一份，netbus 按发送序号去重；本层再按帧序号去重，同一帧不应用两次。
- 现场数据心跳：备机每应用一帧断面就写一次实时库心跳（`beatData`）。备机上的人机和历史存储看到的现场数据是否还在刷新，靠这个心跳（同步停了，心跳也停，超过 10 秒按断开）。
- 备机成批写断面：遥测 `updateYcImages`，遥信 `updateYxImages`，遥脉 `writePowers`。只有断面表真的满了（点数到上限）才报容量不够，写在标准错误，见 `qt/src/rtdb/README.md`「容量」；加锁超时返回 0 条不算容量问题。
- 同步计数写进只读状态文件的 `sync` 对象（发出的帧数、字节数、增量条数、校核帧、重发、全量、确认序号、
  应用帧数与条数、重复帧、缺号请求、跳到、校正、扫描耗时、netbus 双网收到与去重数）。

### 实测（4 核，本机回环，`arp_standby_sync_check --points 100000 --seconds 10`）

每个断面表 10 万点（共 30 万点），负载每秒改写 10 万个遥测：

| 项 | 数 |
| --- | --- |
| 同步滞后（主机写入到备机断面可见，每 200 毫秒一个探针） | p50 142 毫秒，p90 193 毫秒，p99 245 毫秒 |
| 带宽（每个平面） | 约 1.1 MB/s，26 帧每秒，约 9.3 万条增量每秒 |
| 主机扫描 30 万点 | 平均 12 毫秒，最长 49 毫秒 |
| 丢 5 帧后补齐 | 缺号请求、按段重发，无全量，无校正 |
| 负载结束后两边整表比较 | 一致 |

原来的做法（每 200 毫秒一帧完整断面，正文上限 59000 字节）每个表超过约 1300 点就整帧不发，10 万点下备机收不到。

## 改库同步

在线改库日志（`arp_dbmodify` 的 `DbModifyServer`：CFGMODIFYINDEXLOG、CFGMODIFYLOG、RTMODIFYONLINE 按
UPDATEDBVERSION 连续编号，DBMODIFYVERSION、TABLEMODIFYTIME 是当前值）在两个节点之间经同一条 netbus 追平
（`src/modify_sync.h`），追平后用 `arp_dbsync` 的版本通道核对。

- 两个节点每秒报告一次本机版本，版本变了、角色刚判清时立即报告。主机提交后已知对端版本的直接推增量。
- 角色用 `dbsync::resolveNodeRoles` 判：本机与对端各一条记录，MAINSLAVESTATUS 取写回 RTNODEINFO 的同一个值
  （对端心跳超时记未定），HOSTSLAVEPROP 取配置。一主一备时版本高的一方把增量发给版本低的一方：平时主机发给备机；
  主机重启（没有库时版本从 0 起，有库时从库里装回）或备机临时升主时提交过，由版本高的备机发给主机。
  双主、对端不在、未定时不同步。
- 增量：`syncAfter(对端版本)` 用 QDataStream 序列化，一次只带一段连续版本（估算约 200 KB 封顶，单个版本再大也
  整段带上），切成 48000 字节的块发（netbus 正文上限 60000）；对端拼完应用（`applySync` 校验连续性与明细条数），
  再报告新版本，主机接着发下一段。起点不是本机当前版本的段是过时的重复，丢掉。
- 核对：备机追平到主机的版本后请求一次主机的版本通道（DBMODIFYVERSION 与全部 CFGMODIFYINDEXLOG），用
  `dbsync::versionChannelsEqual` 与本机比较，结果写进状态文件。
- 提交只在主机上做；对端在、且对端报告的版本比本机高时拒绝（先追平，避免分叉）；日志还没从库里装回时拒绝。
- 运行中组态工具写进库的版本（canvas、dbmaint 经统一提交入口 `arp_operate_modify` 写全五张版本表，见
  docs/data/online-modify.md）：节点每秒读一次库里的 `MAX(RTMODIFYONLINE.UPDATEDBVERSION)`，比内存新就读出这一段
  （上界取先读到的最大版本），按 `applySync` 装进内存日志，之后照上面的规则同步给对端，对端写进自己的库。
  内存里还有没写进库的版本时先不读，等写完。工具写进哪台机器的库都行：写进备机的库时备机版本高，由备机发给主机。
- 落库（给了 `--db-config`，`src/modify_log_store.h`）：启动时把库里的日志装回内存，内存里比库新的版本由节点
  主循环写进库，驱动支持事务（arp_db ABI 3）时一段一个事务，失败整段回滚、隔一秒重写；旧驱动逐条自动提交，
  先删掉上次写到一半的残行。两个节点共用一个库时，后写的一方看到库里已有这些版本就不重复插入。
  日期列在 oracle、达梦上用 TO_DATE / TO_CHAR，其他驱动收发 `yyyy-MM-dd HH:mm:ss` 文本。

### 实测（4 核，本机回环，SQLite，`arp_standby_pair_check`）

| 项 | 数 |
| --- | --- |
| 主机连续提交 4 批（3 批各 5 条，1 批 120 条每条 1000 字，约 250 KB），备机追平、核对一致、两边写库 | 300–400 毫秒，2 到 3 段，8 到 10 块 |
| 原主机重启：从库里装回 4 个版本，再从备机追平第 5 个（含重新选主） | 约 500 毫秒（无库时从 0 追平 5 个约 700 毫秒） |
| 写库一段（120 条明细：CFGMODIFYLOG、RTMODIFYONLINE 各 120 行，另 3 行） | 一个事务约 4 毫秒；旧驱动逐条自动提交约 200 毫秒，追平 800–900 毫秒 |
| 组态工具经统一提交入口往主机的库提交一个版本，到两边内存、两个库都有并核对一致 | 0.66–0.71 秒（读库周期 1 秒，6 次）；往备机的库提交，0.26–1.1 秒 |

### 已知限制

- 不经统一提交入口、直接写 CFGMODIFYINDEXLOG、DBMODIFYVERSION 而不带明细的库（统一入口之前的组态工具写过的库），
  装入时校验不过，节点不落库（状态 `storeError` 给出原因），只在内存里同步。
- 节点自己提交（自检的节点命令）与工具在同一个读库周期里都提交时，两边会编出同一个版本号；后写库的一方按「库里已有」
  只记已写，内容不同只能由版本通道核对发现（`channelEqual` 为 0）。产品里只有工具经入口提交，没有这个情况。
- 双主期间各自提交过、版本号相同而内容不同（分叉）时只能由核对发现（`channelEqual` 为 0），不自动回退。
- 同步的是改库日志本身；把 CFGMODIFYLOG 的修改内容应用到备机的配置表，要等 CONTENTBEFORE/CONTENTAFTER
  的格式确认。

## 事件与状态同步

scada 只在主机上产生事件（段头节点角色，见下节），备机的 scada 只取空队列。节点把主机产生的事件行、
人工状态带到备机，把备机上的人机请求转给主机执行，备机升主后未确认的告警不丢、不重复。

事件行复制（`src/event_sync.h`，报文正文首字节 `E`，给了 `--db-config` 才工作）：

- 对应的表：HTCOSLOG、HTSOELOG、HTBREAKLIMITLOG、HTOPERATIONLOG，只复制本站事件（REMOTEID = 0）。
- 两个节点每 100 毫秒报告本机库里四张表各自的最大 LOCALID。角色判清（一主一备，`dbsync::resolveNodeRoles`，
  与改库同步相同）时，LOCALID 大的一方把大于对端报告值的行按 LOCALID 升序发给小的一方，一条报文约 48 KB，
  一次最多 4 条；对端应用后立即再报告，发送方接着发。平时是主机发给备机；备机升主期间新产生的行，原主机恢复后发回去。
- 接收方插入前先查本机库里这段 LOCALID 已有的行，已有的跳过（两台共用一个库、重发、双主期间各自编过同号的行），
  一批行一个 arp_db 事务。值按驱动读出的文本原样写回，两台要用同一种库。
- 确认对账：备机每秒把本机库里未确认的变位行（HTCOSLOG.FLAGACK，最新的最多 1000 个）的 LOCALID 发给主机，
  主机回其中已确认的行与 ACKPERSON，备机写成已确认。确认只增不减。
- 角色判不清（双主、对端不在）时不复制。

人机请求转发与人工状态（`src/state_relay.h`，报文正文首字节 `F`）：

- 备机节点用只读游标（`readAckSince`、`readCommandSince`、`readManualSince`）读本机实时库的确认、遥控请求、
  人工命令队列，原样转给主机节点，主机节点写进本机队列，由主机的 scada 执行。确认在主机写库后经上面的对账回到
  备机库；遥控的 HTOPERATIONLOG 行随事件复制回来。节点自己的命令（`kNodeCommandStep`）不转。
- 转进来的请求记下指纹，角色刚好翻转时不再转回去；备机刚成为备机时游标从队列末尾开始，只转之后的请求。
- 主机每 250 毫秒列出本机断面上处于人工状态（置数、封锁）的点，有变化时、或每 5 秒发一次全表；备机按表设本机断面
  的人工状态（值与品质由断面同步带过来）。点还没有断面时设不上，每 250 毫秒再对一次。升主后 scada 按断面上的人工状态
  补人工点记录、从库里重装 LOCALID 序号（scada 一侧，见 qt/src/scada/README.md）。
- 遥控结论回备机：主机节点用只读游标读本机结果队列里 scada 写的结论（`source` 为 scada、带请求编号的），原样转给备机
  （报文 `R`），备机节点写进本机结果队列。人机连着备机的实时库时，照常用 `readControlResultSince` 按请求编号读到自己的结论
  （备机的 scada 取到时跳过）。刚成为主机时游标从队列末尾开始，只转之后的结论。

人机（告警窗）按 LOCALID 增量读库，升主后游标不变就不会重复弹出；人机连备机的实时库时，确认与遥控请求经上面的转发到主机，
遥控结论经上面的转发回到备机。

### 实测（4 核，本机回环，SQLite，`arp_standby_events_check`，7 次）

| 项 | 数 |
| --- | --- |
| 19 条变位 + 1 条 SOE 复制到备机库 | 130–210 毫秒 |
| 备机上遥控：从备机写命令到备机结果队列读到结论（选择、执行都含本进程在主机上写装置回执，自检 6 次） | 选择 121–141 毫秒，执行约 121 毫秒，没选择就执行的拒绝 101–121 毫秒 |
| 单条变位从前置写入到出现在备机库（10 个探针） | p50 98–111 毫秒，最大 112–155 毫秒（报告周期 100 毫秒） |
| 备机上确认：主机库已确认 / 两库都已确认 | 48–73 毫秒 / 51–77 毫秒 |
| 备机上置数：转给主机执行，人工状态回到两边断面 | 120–325 毫秒 |
| 杀主机（节点与 scada）后备机升主 | 977–1053 毫秒；未确认告警保留，新变位序号接着编、不重复 |
| 原主机重启后重新为主、两库一致 | 814–866 毫秒 |

### 已知限制

- scada 的确认只写变位行（HTCOSLOG），对账也只对这张表；SOE、越限、操作记录只复制行。
- 双主期间两边各自编了同号的行时各自保留自己的，不合并；人机按 LOCALID 读库时会看到两边不同的内容。
- 事件只在给了 `--db-config` 时复制；不给库的节点只做断面与人工状态同步。

## 实时库与节点角色

- 节点缺省自己建实时库段（自检用）；`--attach` 时附着 arp_rtdbmng 已经建好的段（产品部署，与 scada 共用，最多等 20 秒）。
- 判定结果写进段头的节点角色（`setNodeRole`）：本机为主写 1，其余（还没判定、备、双主）写 2，scada 据此决定是否产生事件；
  节点正常退出时写回 0（scada 按单机工作）。节点被强制结束时角色停在最后写的值。

## 节点命令

自检经节点所在实时库的命令队列（`writeCommand`，`CTRLSIGNALID` 取 `PairCommand`，`controlStep` 取 `kNodeCommandStep` = 100）
控制节点。节点用只读游标读命令队列（`readCommandSince`），只认这个阶段值，scada 取走时按未知阶段忽略：
1、2 切断、恢复 A 平面，3、4 切断、恢复 B 平面，5 正常退出并释放实时库段，6 备机丢掉接下来 5 个同步数据帧，
7 本机提交一批合成的在线改库（`SETTINGVALUE` 条明细，每条 `CONTENTAFTER` 为 `OPERTYPE` 个字符；只进改库日志）。
自检收尾用 5 而不是强制结束：Linux 上被强制结束的进程留下的 System V 段要等下次同名建段才回收。

节点的 netbus 进程名用 `--bus-name` 给（缺省 `standby_node`），两个节点取同一个值。接收端只投递给本机登记过的
进程名，所以同一台机器上另一对节点误连到本端端口时，报文被丢弃，不会串进本对的判定和同步。
任一平面的端口绑不上时节点以退出码 3（`kNodeExitNetworkUnavailable`）退出，而不是不带网络运行（那样它会自己升主）。

## 自检隔离

两个自检（`standby_pair`、`standby_sync`）可以与别的自检、别的工作树的自检同时跑：
- 实例名、netbus 进程名带进程号和 32 位随机数；状态文件与库在 `QTemporaryDir` 里。
- 端口段在 20000–32000 里随机选（`tests/loopback_ports.h`）。这一段在 Linux（32768 起）和 Windows（49152 起）的
  临时端口范围以外，别的进程的出站连接占不到，节点的出站连接也不会自连到对端还没监听的端口。
  别的自检同时选中同一段时节点以退出码 3 退出，自检换一段端口重起（最多 5 次）。
- 收尾经命令 5 让节点正常退出、释放实时库段。

## 交接与恢复

- 主机故障（进程被杀）：备机在心跳超时后升主。自检测得约 1 到 2 秒。
- 主机偏好的节点恢复后，按现有判定规则重新成为主，另一个回到备。
- 两个节点各自判定，交接时两边同时读到主的窗口不超过一个心跳周期（自检上限 1000 毫秒，本机测得约 180 毫秒）。
- 双网单断：一张网卡切断时，只要另一张在，角色不变。自检用命令切断本机网卡来模拟。

## 只读状态接口

每个节点把状态写进 `--status-file` 指定的 JSON 文件（内容变化时重写，原子替换）。启动器和人机只读这个文件，节点不读它。字段：

| 字段 | 含义 |
| --- | --- |
| `name` | 节点名 |
| `role` | 本机角色（1 主，2 备，0 未知，3 双主） |
| `peerRole` | 对端角色，由本机判定给出 |
| `localCard1`、`localCard2` | 本机两张网卡状态（1 在线，0 不在线） |
| `switches` | 切换记录条数 |
| `started` | 判定是否已启动 |
| `hostSlaveProp` | 本机主备偏好 |
| `sync` | 断面同步计数（见上） |
| `modify` | 改库同步：`version`、`peerVersion`、`commits`、`snapshotsSent`、`chunksSent`、`snapshotsApplied`、`versionsApplied`、`applyErrors`、`checks`、`checkedVersion`、`channelEqual`（-1 未核对、0 不一致、1 一致）、`rolesReason`、`lastError`、`lastCommitError`；落库 `storeEnabled`、`storeReady`、`loadedVersion`（从库里装入的最高版本）、`persistedVersion`、`storeWrites`、`storeRuntimeLoads`（运行中从库里装入新版本的次数）、`storeFailures`、`storeLastFlushUs`、`storeError` |
| `events` | 事件复制：`localMax`、`peerMax`（四张表的最大 LOCALID，顺序 HTCOSLOG、HTSOELOG、HTBREAKLIMITLOG、HTOPERATIONLOG）、`rowsSent`、`rowsInserted`、`rowsSkipped`、`acksApplied`、`failures`、`lastError` |
| `relay` | 请求转发与人工状态：`acksForwarded`、`commandsForwarded`、`manualForwarded`、`requestsInjected`、`holdListsSent`、`holdChanges`；遥控结论 `resultsRelayed`（主机转出）、`resultsInjected`（备机写进） |
| `rolesResolved` | 一主一备是否已判清（事件复制与转发只在判清时工作） |

## 切换结果写回已有列

- 节点给了 `--db-config <ini>` 时，经 arp_db（参数绑定）把判定结果写回 RTNODEINFO，按 NODENAME 找行：
  本机一行写 MAINSLAVESTATUS（判定的运行主备）、NODESTATUS（在线）、CARD1STATUS、CARD2STATUS；
  对端一行（`--peer-name`）写本机对它的判断，心跳超时记 NODESTATUS 离线、MAINSLAVESTATUS 未定。
  两台机器各用各的库时每个库都有完整的两行；共用一个库时两边稳定后写的值相同。
- 值没变不写；写失败隔一秒重连再写，不阻塞判定。状态文件多两个计数 `nodeInfoWrites`、`nodeInfoFailures`。
- 取值只在 `include/arp/standby/column_values.h` 定义（MAINSLAVESTATUS 1 主、2 备、0 未定；NODESTATUS 1 在线、0 离线），
  dbsync、dbmodify 也从这里取。NS3000 原取值未知，**待现场确认**，确认后只改这一处。
- 启动器和人机仍读只读状态文件。

## 已知限制

- 节点配置（节点名、偏好、端口）由命令行给，站点配置未接入。
- 切换记录只保留最近 `kMaxSwitchRecords` 条，状态文件只给条数。
- 心跳超时与同步周期在本机回环上验证，真实网络上的时延与丢包未测。
