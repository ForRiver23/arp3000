# 在线修改的统一提交入口（设计稿）

数据配置分道 L3，2026-11-14。对应 perf 交接「④ 余下」：组态工具改了配置以后，各写各的版本记录，
有的只写 `CFGMODIFYINDEXLOG` 和 `DBMODIFYVERSION`、不写 `CFGMODIFYLOG` 明细，这样的库主备节点装不进
（`ModifyLogStore::load` 校验不过，节点只在内存里同步，不落库）。本稿定下五张版本表各列怎么填，
并给出统一的提交入口 `arp::operate::OnlineModifyLog`（`qt/src/operate/modify`，库 `arp_operate_modify`）。
原系统没有留下来的取值，在第 6 节列为待用户提供，代码里先用暂定值，确认后只改入口一处。

## 1. 现状

| 写的地方 | 写了什么 | 问题 |
| --- | --- | --- |
| canvas `CanvasVersionChannel`（画布保存，`CanvasSaveService`） | 一行 `CFGMODIFYINDEXLOG`（ID 取毫秒数取模，INDEXID 填 PICID）、`UPDATE DBMODIFYVERSION`，SQL 拼字符串 | 没有明细和在线记录；INDEXID 不是版本号；只走内存会话，真库路径 `PictureRepository` 反而什么都不记 |
| canvas/studio `PictureRepository`（组态工具画面页，真库） | 只改 `PICFILEINFO`、`SCENEFILEINFO`、`SYMBOLGRPPOLICYINFO` | 不记版本，备机不知道画面改过 |
| draw `VersionChannel`（快速编辑） | `INSERT/UPDATE DBMODIFYVERSION`，只进 draw 自己的内存会话 | 不连真库；`arp_draw` 按 ROADMAP 退役 |
| dbmaint「版本升级」页 | 手填 `DBMODIFYVERSION` 三列；写回 `SYSINFOTABLE` 的配置版本 | 改库标志可以被手工改成与日志不符；改系统参数不记版本 |
| studio `StudioStore`（数据库组态各表的增删改） | 直接 `INSERT/UPDATE/DELETE` 配置表 | 不记版本 |
| 主备节点 `arp_dbmodify` + `standby/ModifyLogStore` | 五张表齐全，一次提交一个版本 | 只在节点进程里，组态工具用不上 |

节点装库日志的规则（`DbModifyServer::applySync`，从版本 0 起整段应用）：

- 版本号 = `RTMODIFYONLINE.UPDATEDBVERSION`，从 1 起连续；
- 每个版本恰好一行 `CFGMODIFYINDEXLOG`，`INDEXID` 等于版本号；
- 每个版本至少一行 `RTMODIFYONLINE`，`CFGMODIFYLOG`（`INDEXID` 等于版本号）的行数与它相同；
- 三张表的 `ID` 各自不重复；`MODIFYUSER`、`SAVEUSER` 不能为空；文本不超过列宽；
- 有版本时必须有 `DBMODIFYVERSION` 行。

统一入口写出的行满足上面全部规则，自检 `operate_modify` 用 `DbModifyServer::applySync` 直接核对。

## 2. 一次在线修改 = 一个版本

调用方给一份「修改请求」：说明（≤80 字）、修改人、保存人、来源（数据库组态、画面、数据库维护）、
是否保存历史，以及若干条改动；每条改动是一张表里一行的新增、修改或删除。入口在**一个事务**里：

1. 先执行调用方的数据改动（回调，可省略）；
2. 读当前头：`RTMODIFYONLINE.UPDATEDBVERSION`、`CFGMODIFYINDEXLOG.INDEXID`、`CFGMODIFYLOG.INDEXID` 三者的最大值，
   三张日志表各自的最大 `ID`；
3. 新版本号 = 最大值 + 1，写五张表（第 3 节）；
4. 提交。任何一步失败整体回滚：数据和记录要么都在，要么都不在。

驱动不支持事务（ABI 版本 1、2）时按顺序逐条执行，失败时可能留下半截，错误信息里写明；现行四个驱动都是版本 3。
两个工具同时提交时会算出同一个版本号，`RTMODIFYONLINE` 的主键挡住后提交的一方（整体回滚），由调用方提示重试。

## 3. 各列怎么填

时间一律取提交时刻，截到秒（Oracle `DATE`）。Oracle、达梦用 `TO_DATE(?, 'YYYY-MM-DD HH24:MI:SS')` 绑定，
SQLite、MySQL 直接绑定 `yyyy-MM-dd HH:mm:ss` 文本（与 standby 写库一致）。文本全部参数绑定，不拼值。

### CFGMODIFYINDEXLOG（每个版本一行）

| 列 | 填法 |
| --- | --- |
| ID | 本表最大 ID + 1 |
| INDEXID | 版本号 |
| MODIFYTIME | 提交时刻 |
| MODIFYCONTENT | 调用方的说明，如「画面保存：主接线图」「修改遥测点表」；超过 80 字截断 |
| SAVEHISTORY | 1 保存（缺省）。数据库维护的历史清理会删「保存历史为 0 且过了保存年限」的行，删了版本就不连续，节点装不进，所以入口缺省写 1（见第 6 节第 3 条） |
| MODIFYUSER | 登录用户名；没登录（组态工具只读时不会走到这里）时写「组态工具」 |
| SAVEUSER | 保存的人；组态工具里与修改人相同 |
| INDEXTYPE | 来源（暂定）：1 数据库组态、2 画面、3 数据库维护。画布原来就写 2 |

### CFGMODIFYLOG（每条改动一行）

| 列 | 填法 |
| --- | --- |
| ID | 本表最大 ID + 1，依次加一 |
| INDEXID | 版本号 |
| TABLETYPE | 表号（暂定）：表在 `oracle_structure.sql` 里的建表顺序，从 1 起（`tableTypeOf`）。原系统表号未知 |
| RECORDID | 改动行的主键值。主键不是单个整数列的表（如 SCENEFILEINFO 以外的复合键表）写 0，键放 CONTENTBEFORE/AFTER |
| CONTENTBEFORE | 改动前的内容。**格式原系统未知，待用户提供**；在那之前写 NULL |
| CONTENTAFTER | 改动后的内容。同上，写 NULL |
| RES | 原系统用途未知，写 NULL |

### RTMODIFYONLINE（每条改动一行，与 CFGMODIFYLOG 一一对应）

| 列 | 填法 |
| --- | --- |
| ID | 本表最大 ID + 1，依次加一（主键） |
| TABLETYPE | 同 CFGMODIFYLOG |
| TABLENAME | 表名（大写原名） |
| RECORDID | 同 CFGMODIFYLOG |
| MODIFYTIME | 提交时刻 |
| UPDATEDBVERSION | 版本号 |
| MODIFYTYPE | 改动类别（暂定）：1 新增、2 修改、3 删除 |
| DBTYPE | 原系统含义未知（可能区分实时库与历史库），暂写 0 |

### TABLEMODIFYTIME（每张改过的表一行，当前值）

TABLEID = 表号（同 TABLETYPE），TABLENAME = 表名，MODIFYTIME = 提交时刻。按 TABLEID 先删后插。

### DBMODIFYVERSION（当前值，ID = 1 一行）

MODIFYFLAG = 1（已发布），DBVERSION = 提交时刻，MODIFYRESULT = 1（成功）。取值与节点相同，
定义在 `arp/standby/column_values.h`（待现场确认，确认后只改那一处）。按 ID 先删后插。

## 4. 接口

```cpp
#include "arp/operate/online_modify.h"

arp::operate::OnlineModifyRequest request;
request.summary = tr("画面保存：%1").arg(name);
request.modifyUser = user;
request.saveUser = user;
request.source = arp::operate::OnlineModifySourcePicture;
request.changes.append(arp::operate::OnlineModifyChange::update(QStringLiteral("PICFILEINFO"), picId));

arp::operate::OnlineModifyLog log(db);
qint64 version = 0;
QString error;
// 数据改动放进回调，与版本记录同一个事务。
if (!log.commit(request, [&](QString *why) { return db->execParams(sql, params, why); },
                &version, &error)) {
    // 整体回滚了，error 是原因
}
```

`OnlineModifyChange::insert/update/remove(表名, 主键)` 三个便捷构造；表名不在结构文件里时拒绝。
调用方已经开了事务时（`Database::inTransaction()`），入口不另开，记录随调用方的事务提交或回滚。

## 5. 调用方的改法（本次提交）

| 模块 | 改法 |
| --- | --- |
| canvas | 删掉 `CanvasVersionChannel`（只在内存会话里拼 SQL 写版本两表）；`CanvasSaveService` 只写画面，不再写版本表 |
| canvas/studio `PictureRepository` | 保存、新建、复制、改名、删除画面经入口提交：画面行的改动与版本记录同一个事务；来源「画面」 |
| dbmaint「版本升级」「历史清理」页 | 接了配置库时，写回配置版本、历史数据保存年数经入口提交（改 SYSINFOTABLE 一行，来源「数据库维护」，修改人取组态工具当前用户）；手填改库版本去掉，三列只读显示，由入口维护。内存会话（演示、自检）照旧只写数据 |
| draw | 不改：只连自己的内存会话，写不到真库，按 ROADMAP 退役 |

第二轮（2026-11-14 之后）：studio `StudioStore`（数据库组态各表的增、改、删，点表页一次保存多行，
新建装置按模板生成点，删除装置连同点）也经入口提交：一次保存是一个事务、一个版本（来源「数据库组态」），
中途失败整次回滚、不记版本、缓存从库里重读；合成数据不记版本；模板点表（每个模板一张表，不在结构文件里）
记成 `CFGUNITMODEL` 这个模板一行的修改。

## 6. 待用户提供或确认

1. **CFGMODIFYLOG.CONTENTBEFORE / CONTENTAFTER 的格式**（原系统一行内容怎么编码：列序、分隔符、转义、
   超过 1024 字时怎么办）。没有它，备机只知道哪张表哪一行改了，不能照着内容改自己的配置表
   （现在两边多数情况共用一个库，或备机整表重读）。最好给几行现场库里的原文。
2. 原系统的**表号**（TABLETYPE、TABLEMODIFYTIME.TABLEID）、**MODIFYTYPE**、**DBTYPE**、**INDEXTYPE** 的取值，
   以及 **RES** 的用途。
3. **SAVEHISTORY** 的含义：现在入口一律写 1，数据库维护的历史清理就不会删版本记录；如果原系统确实要清理，
   清理要按整版本删（三张日志表一起），节点也要能从中间版本起装，这要与性能分道一起改。
4. 数据包导入、备份恢复是否也算一次在线修改：恢复是整库替换（日志表也在里面），不记；
   按主键合并导入可能一次改几万行，逐行记 CFGMODIFYLOG 太大，建议每张表记一行（RECORDID 写 0），请确认。

## 7. 需要其他分道做的

- 性能分道（standby）：节点只在启动时从库里装日志；运行中组态工具写进库的新版本，节点要周期读
  `MAX(RTMODIFYONLINE.UPDATEDBVERSION)`，比内存新就按 `syncAfter` 的格式读出增量 `applySync`，
  否则节点自己的提交会与库里的版本号撞车（`ModifyLogStore::flush` 现在见库里版本不小于自己就只记已写）。

## 8. 运行中的进程怎样知道配置改了（2026-11-17 起）

- 版本号就是统一入口每次提交写的版本：`CFGMODIFYINDEXLOG.INDEXID`，等于 `RTMODIFYONLINE.UPDATEDBVERSION`。
- 宿主：`arp_rtdbmng` 带 `--db-config` 时，每 `--config-poll-ms`（缺省 2 秒，0 不查）读一次库里最大的版本，变了就写进实时库段头
  （`configVersion`，`configGeneration` 加一），标准输出打一行 `arp_rtdbmng config version=N generation=G`。只有宿主查库，各进程平时不碰库。
- 进程：每轮只比段头的代数，变了才查库：`RTMODIFYONLINE` 记着两个版本之间改过哪些表，与本进程装配置用到的表有交集才重装；
  没有交集的记为已看过，不重装。版本号后退（换了库、恢复了备份）或装载时还不知道版本，全部重装。
  判断在 `arp/operate/config_watch.h`（`ConfigWatch`），用法见 `qt/src/operate/modify/README.md`。
- 版本 0 与版本 -1 不同：0 是库里还没有改库记录（`CFGMODIFYINDEXLOG` 为空），是已知的版本，之后改的表照常只与本进程用到的表比对；
  -1 是不知道版本（读不到库、段头也没有版本，代数为 0），装载时给 -1，下一次变化全部重装。以前版本 0 也当成不知道，
  库里第一次改库会让 scada、rtcalc 全部重装，现在不会了。
- 改了哪些表：`ConfigWatch::lastChangedTables()` 给出最近一次判定为要重装时，改到的、本进程用的表（大写原名，升序）；
  全部重装时为空，调用方据此只重读受影响的部分。
- 已经会重装的进程：`arp_scada`（点表、遥控、系统参数、五防规则，原地换配置，运行状态保留）、`arp_rtcalc`（计算函数、计算、计算点，
  新建计算器、预热后替换，旧的在新的装不上时照常运行）。两者在备机上也跟着重装，升主时配置已经是新的。
  人机 `arp_client`（点表、单位、挂牌、图元策略、厂站间隔设备、画面）：改了运行目录的表，重读运行目录和画面清单；
  改到 PICFILEINFO、SCENEFILEINFO、SIGNDATA、SYMBOLGRPPOLICYINFO 时当前画面整幅重载，停在原来的画面，信息卡收起。
  只改了点名、单位等时不重载画面（见 `qt/src/client/README.md`「运行中重装配置」）。
  前置 `arp_front`（`--db` 从库装载时；2026-11-19）：改到端口、装置、四遥点、调度转发、遥控超时（SYSINFOTABLE）、五防的表时
  重读配置，按端口比较：改了的端口停掉（点先置无效）、按新配置重建并重绑点，删掉的端口停掉，新加的起来，没改的端口链路不断；
  调度转发通道按 DIAODUID 同样比较，五防配置重新读（见 `qt/src/front/README.md`「运行中重装配置」）。
- 还不会重装的：前置只读 `front.ini`（不带 `--db`）时不跟库的版本，改了 ini 要重启前置。
- 备机之间的改库日志同步（第 7 节，`DbModifyServer::applySync`）与这里的段头版本是两条路，互不替代。
