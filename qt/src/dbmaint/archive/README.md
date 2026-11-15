# arp_dbmaint_archive：导入、导出、备份、恢复

数据库维护的无界面部分，只链 `arp_db`、`arp_core` 和 QtCore。设计见 [docs/data/backup-design.md](../../../../docs/data/backup-design.md)。用户 2026-11-14 按设计稿第 9 节的建议全部确认。

## 目标

| 目标 | 说明 |
| --- | --- |
| `arp_dbmaint_archive` | 静态库 |
| `arp_dbmaint_archive_check` | 自检，ctest 名 `dbmaint_archive`（SQLite 实跑） |
| `arp_dbarchive` | 命令行程序：备份、恢复、列出、校验、转 CSV，可放进任务计划做定时备份 |
| `arp_dbmaint_dbarchive_check` | `arp_dbarchive` 的自检，ctest 名 `dbmaint_dbarchive` |

## 命令行

```
arp_dbarchive --db-config <ini> --backup <文件或目录> [--scope config|all] [--note <备注>]
arp_dbarchive --db-config <ini> --restore <文件> (--safety-backup <文件或目录> | --empty-target)
arp_dbarchive --list <文件>
arp_dbarchive --verify <文件>
arp_dbarchive --to-csv <表名> --input <文件> --output <CSV 文件>
```

- 给目录时按「库名-YYYYMMDD-HHMMSS.arpbak」在目录里取名，定时备份只要给备份目录。
- 口令只从连接配置的 `password_env` 指的环境变量读（`ARP_DB_PASSWORD`），没有口令参数。
- 返回 0 成功、1 运行失败、2 用法错误；错误写到 stderr，格式为「arp_dbarchive: 内容」。Qt 的警告不打到终端。

## 表目录

[`src/table_catalog.inc`](src/table_catalog.inc) 由 [`db/ghlxagc-scada/tools/build_catalog.py`](../../../../db/ghlxagc-scada/tools/build_catalog.py) 从 `oracle_structure.sql` 生成，不手改。

- **内容**：139 张业务表的列名、列序、类型、长度、可空、有没有缺省值、主键，以及「配置」「历史与日志」分组（历史与日志 28 张，见设计稿附录 A）。有没有缺省值不进结构版本（导入用它判断必填列）。
- **结构版本**：目录规范文本的 SHA-256，写进每个文件。恢复时结构版本必须相同。
- **改源或分组后**：重新生成，再用 `--check` 核对。

## 文件格式

备份文件 `.arpbak` 和数据包 `.arpdat` 用同一种单文件容器，只用 QtCore 的 `qCompress`、`QJsonDocument`、`QCryptographicHash`。格式细节在 [`src/archive_format.h`](src/archive_format.h)：

- 文件头；
- HEAD 块（用途、时间、来源库、结构版本、范围、备注）；
- 每张表一组块：TABL（列）、若干 ROWS（每块原文不超过 1 MB）、TEND（行数和 SHA-256）；
- MANI 清单；
- 文件尾：清单的位置和整文件 SHA-256。

写法与读法：

- 先写 `.part`，完成后改名；出错或取消时删掉。
- 值带类型：NULL、文本、二进制三者分开，二进制含 0 字节也原样保存。
- 日期统一成 `YYYY-MM-DD HH:MM:SS`。
- 数值按库给出的文本保存。

## 接口

- [`backup_service.h`](include/arp/dbmaint/backup_service.h)：`backupDatabase`、`restoreDatabase`、`inspectArchive`、`verifyArchive`。
- [`package_service.h`](include/arp/dbmaint/package_service.h)：
  - 数据包：`exportPackage`、`previewPackage`、`importPackage`，范围按表、按厂站、按模板；
  - 单表 CSV：`exportTableCsv`、`previewTableCsv`、`importTableCsv`。
- [`archive_writer.h`](include/arp/dbmaint/archive_writer.h) / [`archive_reader.h`](include/arp/dbmaint/archive_reader.h)：容器读写。
- [`table_catalog.h`](include/arp/dbmaint/table_catalog.h)：表目录。

进度与取消用 `ArchiveProgress`。写库的操作都要求驱动支持事务（arp_db ABI 版本 3），一个事务里做完，失败或取消时整体回滚。

## 规则

- **备份**：
  - 范围有「仅配置」（缺省）和「配置和历史」两档；
  - 配置表在一个只读事务里读；
  - 开始和结束各读一次 `DBMODIFYVERSION`、`TABLEMODIFYTIME`，不同就判定备份期间配置被修改，备份失败；
  - 有已发布但未成功的在线修改时不备份。取值来自 `arp/standby/column_values.h`。
- **恢复**：
  - 先完整校验文件；
  - 覆盖当前库时先自动备份同一范围，这一步失败就不恢复；
  - 恢复到空库时，范围内的表必须都为空；
  - 在一个事务里逐表 `DELETE` 再参数化 `INSERT`，不用 `TRUNCATE`（Oracle、达梦、MySQL 的 DDL 会隐式提交），每表核对行数；
  - 最后把 `DBMODIFYVERSION` 的 `DBVERSION` 改成恢复时刻，`MODIFYFLAG` 标成已发布，`MODIFYRESULT` 标成成功，备机据此重新同步；没有版本行时补一行 `ID` 为 1。
- **导入**：
  - 冲突策略有遇冲突停止（缺省）、跳过已有、覆盖已有、整表替换四种；
  - 内容相同的行一律跳过；
  - 没有主键的表只能追加或整表替换；
  - 按厂站导出的包做整表替换时，只删该厂站的行；
  - 不做编号重排。
- **校验**：
  - 不能为空的列要有值；
  - 数值能解析，`NUMBER(p,0)` 必须是整数；
  - 日期能解析；
  - 长度不超限：`VARCHAR2` 按 UTF-8 字节，`NVARCHAR2` 按字符；
  - 文件内主键不重复。
- **CSV**：
  - 编码 UTF-8，导出带 BOM，导入收带不带 BOM 的 UTF-8，不是 UTF-8 时报错；
  - 第一行是原列名；
  - NULL 写成空字段，空串写成 `""`；
  - 二进制写成 `base64:` 开头的文本；
  - Excel 存一次会丢掉 NULL 与空串之分，超过 32767 字符的单元格会被截断，含二进制的表建议用数据包。

## 未在真库验证

本机只有 SQLite，下面几项只按代码和 Qt 5.15 驱动行为核对，没有在真库上跑过：

- **Oracle**：会话先设 `NLS_NUMERIC_CHARACTERS`；日期用 `TO_DATE`；Qt 的 Oracle 驱动按 LONG RAW 绑定二进制，大二进制的绑定也没验证；
- **达梦**：日期用 `TO_DATE`；只读事务用 `SET TRANSACTION READ ONLY`，不支持时只靠前后版本比对；
- **MySQL**：标识符用反引号；`max_allowed_packet` 限制大二进制的写入。
