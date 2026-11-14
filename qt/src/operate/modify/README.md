# 在线修改的统一提交入口（operate/modify）

组态工具改了配置表以后，经 `arp::operate::OnlineModifyLog` 在同一个 arp_db 事务里写版本记录，
主备节点（`arp_dbmodify`、standby 的改库日志）照版本同步。设计、各列填法和待用户确认的取值见
[docs/data/online-modify.md](../../../../docs/data/online-modify.md)。

## 对应的表

`CFGMODIFYINDEXLOG`、`CFGMODIFYLOG`、`RTMODIFYONLINE`（每个版本追加）、`TABLEMODIFYTIME`、`DBMODIFYVERSION`
（当前值，先删后插）。不新建表和列。`DBMODIFYVERSION` 的取值用 `arp/standby/column_values.h`（只用头文件）。

## 目标

| 目标 | 说明 |
| --- | --- |
| `arp_operate_modify` | 静态库，链 `arp_db`、Qt5::Core |
| `arp_operate_modify_check` | 自检，ctest `operate_modify` |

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
