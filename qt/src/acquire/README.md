# 采集与历史配置表结构体（acquire）

本模块按 `db/ghlxagc-scada/source/oracle_structure.sql` 提供前置采集、IEC 61850 建模、调度转发与历史存储相关数据库表的纯 C++11 内存结构体定义（列名保持原表大写），供 `arp_config`、`arp_hisstore_query` 等后台模块共用。命名空间 `arp::acquire`。

## 目录

- `include/arp/acquire/`：对外头文件（`acquire_tables.h`、`front_tables.h`、`iec61850_tables.h`、`dispatch_tables.h`、`history_tables.h`）。
- `src/`：编译锚点实现（`acquire_tables.cpp`）。

## 对应的表

- 前置通讯与通道：`RTNODEINFO`、`CFGSECTION`、`SECTMODEL`、`CFGCOMMPORT`、`PORTMODEL`、`PORTMODEL1`、`PROTOCOLS`、`STDPROTOCOL`、`WHOLEYKSIGS`
- IEC 61850 建模：`LDTABLE61850`、`RCBTABLE61850`、`SGCBTABLE61850`、`GOCBTABLE61850`、`VARASSOCTABLE61850`、`SOEASSOCTABLE61850`
- 调度转发与主机转发：`CFGHOST`、`CFGDIAODU`、`CFGDIAODUSIG`、`YCDDSCOPEMODEL`
- 历史存储与运行事件日志：`HTDAYSTORE`、`HTDAYSTORE_DATA`、`HTLOCALID`、`HTCOSLOG`、`HTSOELOG`、`HTBREAKLIMITLOG`、`HTOPERATIONLOG`、`HTUSERLOG`、`HTMODIFYINFO`、`HTEQUIPCHECKLOG`、`HTFAULTCURVELOG`、`HTFAULTREMLOG`、`HTRLYSOELOG`、`HTRLYSELFCHECKLOG`、`HTRLYSETTINGLOG`、`HTRLYSETTINGCONSISTLOG`、`HTRLYWAVEANDLOGICLOG`、`SERVEREXITLOG`、`SYSERRORINFO`

## 目标清单

| 目标 | 类别 | 说明 |
| --- | --- | --- |
| `arp_acquire` | 静态库 | 采集、61850、调度转发与历史日志结构体库（依赖 `Qt5::Core`） |
