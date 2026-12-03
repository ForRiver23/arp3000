# 操作、数据库驱动与在线修改公共层（operate）

本目录聚合厂站控制/人机公共表结构、统一数据库抽象层与四套 C ABI 数据库驱动，以及用户权限目录和在线修改统一提交入口。子域说明分别见 `db/README.md`、`users/README.md`、`modify/README.md`。

## 目录

- `db/`：统一数据库接口库 `arp_db`（`arp::db`）及四套 `MODULE` 驱动（MySQL、Oracle、达梦 DM8、SQLite），另含主连接样例 `database.ini.example`。
- `users/`：基于 `CFGSYSUSER` 的数据库用户目录与口令/角色映射库 `arp_operate_users`（`arp::operate`）。
- `modify/`：在线修改版本记账与表变更监听库 `arp_operate_modify`（`arp::operate`）。
- `control/`：五防、顺控、AGC/AGVC、VQC 相关表结构体头文件（`arp_operate_control`）。
- `hmi/`：画面、报表、挂牌、系统参数、用户日志相关表结构体头文件（`arp_operate_hmi`）。
- `tests/`：数据库方言、事务、SQLite 端到端自检与合成夹具 `synthetic_fixture.sql`。

## 对应的表

- 用户与权限：`CFGSYSUSER`、`CFGSYSUSERGROUP`、`STDUSERGROUPAUTHORITY`、`USERLOGINFO`
- 在线修改与主备版本：`DBMODIFYVERSION`、`CFGMODIFYINDEXLOG`、`CFGMODIFYLOG`、`RTMODIFYONLINE`
- 控制与人机结构：`AGVCADJUSTOBJ`、`HTAGVCFILE`、`SEQCTRLTICKET`、`SEQCTRLTICKETITEM`、`SEQDEVSTATUSGROUP`、`SEQDEVSTATUS`、`WF*`、`CFGWF*`、`VQC*`、`PIC*`、`REPORT*`、`CELLINFO*`、`SIGNDATA`、`HISSIGNDATA`、`CFGSIGNMODEL`、`SYSINFOTABLE`

## 目标清单

| 目标 | 类别 | 说明 |
| --- | --- | --- |
| `arp_db` | 共享库 | 统一数据库访问、事务与四方言 SQL 封装（不直接链 `Qt5::Sql`，纳入 `ARP_SHARED_LIB_TARGETS`） |
| `arp_db_mysql` / `arp_db_oracle` / `arp_db_dameng` / `arp_db_sqlite` | 驱动模块 | 四套 C ABI 数据库驱动（`MODULE`，仅此处链接 `Qt5::Sql`） |
| `arp_operate_users` | 共享库 | 数据库用户与权限目录（纳入 `ARP_SHARED_LIB_TARGETS`） |
| `arp_operate_modify` | 共享库 | 在线修改统一提交与版本监听（纳入 `ARP_SHARED_LIB_TARGETS`） |
| `arp_operate_control` / `arp_operate_hmi` | 静态库 | 控制与人机表结构锚点库 |
| `arp_db_load_example` | 示例 | 驱动装载示例（仅 `ARP_BUILD_DEMOS` 下编） |
| `arp_db_config_check` / `arp_db_sqlite_check` / `arp_db_dialect_check` / `arp_db_transaction_check` / `arp_operate_users_check` / `arp_operate_modify_check` | 自检 | ctest `db_config`、`db_sqlite`、`db_dialect`、`db_transaction`、`operate_users`、`operate_modify`（另含测试探针 `arp_db_version_probe`） |
