# 在线修改的统一提交入口（operate/modify）

组态工具改了配置表以后，经 `arp::operate::OnlineModifyLog` 在同一个 arp_db 事务里写版本记录，
主备节点（`arp_dbmodify`、standby 的改库日志）照版本同步。设计、各列填法和待用户确认的取值见
[docs/data/online-modify.md](../../../../docs/data/online-modify.md)。

## 对应的表

`CFGMODIFYINDEXLOG`、`CFGMODIFYLOG`、`RTMODIFYONLINE`（每个版本追加）、`TABLEMODIFYTIME`、`DBMODIFYVERSION`
（当前值，先删后插）。不新建表和列。`DBMODIFYVERSION` 的取值用 `arp/standby/column_values.h`（只用头文件）。

## 运行中的进程怎样知道配置改了

`arp/operate/config_watch.h` 给各进程用（设计见 [docs/data/online-modify.md](../../../../docs/data/online-modify.md) 第 8 节）：

- `readConfigVersion`：库里当前的版本（`CFGMODIFYINDEXLOG` 最大的 `INDEXID`，没有记录时为 0）。
- `readChangedTables(after, upTo)`：版本 (after, upTo] 之间改过的表（`RTMODIFYONLINE.TABLENAME`，大写原名）。
- `ConfigWatch`：一个进程一个。`markLoaded` 记下装配置时的段头代数和库里的版本；`changed` 每轮比段头代数（不碰库）；
  `needsReload` 段头变了才查库：版本没变、改的表与本进程无关，记为已看过，不重装；版本后退或装载时不知道版本，全部重装；
  查库失败，之后 5 秒内不再查。`reloaded` 重装成功后记下新版本。
- 版本 0 是库里还没有改库记录（`CFGMODIFYINDEXLOG` 为空），是已知的版本：之后改的表只与本进程用到的表比对，不全部重装。
  版本 -1 是不知道版本：读不到库、段头也没有版本（代数为 0）时，`markLoaded` 给 -1，下一次段头变了就全部重装。
  构造时版本就是 -1。以前版本 0 也当成不知道，库里第一次改库会让 scada、rtcalc 全部重装，现在不会了。
- `lastChangedTables()`：最近一次 `needsReload` 返回真时，改到的、本进程用的表（大写原名，升序）。全部重装（版本后退、装载时不知道版本）时为空。
  人机据此判断要不要重载当前画面（PICFILEINFO、SCENEFILEINFO、SIGNDATA、SYMBOLGRPPOLICYINFO 改了才重载，见 `qt/src/client/README.md`）。

版本由 `arp_rtdbmng --db-config` 定时读出，写进实时库段头（`RtdbMng::publishConfigVersion`），各进程只读段头。
目前用它的是 arp_scada（点表、遥控、系统参数、五防规则）、arp_rtcalc（计算函数、计算、计算点）和人机 arp_client（运行目录与画面，运行中重载）。前置还没有运行中重装。

## 目标

| 目标 | 说明 |
| --- | --- |
| `arp_operate_modify` | 静态库，链 `arp_db`、Qt5::Core。含 `online_modify.cpp`（统一提交入口）和 `config_watch.cpp`（改库感知） |
| `arp_operate_modify_check` | 自检，ctest `operate_modify`；核对统一提交入口的写法，以及 `ConfigWatch` 的判断（段头计数、改的表命中、改的表无关、版本后退、装载时不知版本、版本 0 是已知版本、`lastChangedTables` 给出改的表） |

`src/table_types.inc` 是表号表：`oracle_structure.sql` 的建表顺序（表号 = 位置 + 1，原系统表号未知）。
导出改了要按顺序重写这个文件，自检会对照导出核对。

## 调用方

canvas/studio 的 `PictureRepository`（画面新建、保存、复制、导入、改名、删除），dbmaint 的系统参数写回
（配置版本、历史数据保存年数），studio 的 `StudioStore`（数据库组态的每次保存，调用方自己开事务）。

## 自检

```
arp_operate_modify_check <arp_db_sqlite 驱动> <sqlite/01_schema.sql> <source/oracle_structure.sql>
```

在临时 SQLite 库上提交几个版本，核对五张表各列、数据改动失败时整体回滚、调用方自己开事务时随之回滚、
不对的请求什么也不写，再把库里的日志交给 `DbModifyServer::applySync` 从版本 0 起装（主备节点装得进），
装入后节点的下一个版本接在后面。表号表对照结构文件核对。
