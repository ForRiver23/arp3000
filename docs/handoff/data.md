# 交接：数据配置分道 L3（`lane/data`）

2026-11-14。基线 `lane/l6-ui` 21e05fc（已合入）。工作树 `/home/user/arp3000-wt/data`。

## 已完成（各自单独提交，相关 ctest 通过）

| 提交 | 内容 |
| --- | --- |
| `766b624` | arp_db ABI 版本 3：按连接的开始、提交、回滚，带受影响行数的参数化执行。四个驱动共用 `sql_driver_impl.cpp`，事务走 `QSqlDatabase::transaction/commit/rollback`；MySQL 连接加 `CLIENT_FOUND_ROWS`。C++ 侧 `Database::supportsTransactions/inTransaction/beginTransaction/commitTransaction/rollbackTransaction/execParams(..., qint64 *affected, ...)`，守卫 `arp/db/transaction.h`。自检 `db_transaction`（含只认到版本 2 的测试驱动 `arp_db_legacy_v2_driver`）。MySQL、Oracle、达梦没有真库验证 |
| `f2e5da7` | dbmaint 自检的导出文件和临时库改用 `QTemporaryDir` |
| `ae21148` | 导入、导出、备份、恢复的设计稿 `docs/data/backup-design.md`，第 9 节 D1～D10 **等用户确认** |
| `baea4ee` | arp_config 装载 ARPSET：`ConfigSnapshot::setpoints`、`loadSetpoints`、`findSetpoint`、`setpointsOfUnit` |
| `4937456` | 组态工具合成库改成与 canvas 合成主接线图同一套编号的「示例光伏电站」；`studio_sqlite` 里 `sample_alignment_check.cpp` 逐点核对 |

## 下一步

1. 等用户对备份设计 D1～D10 的答复，按答复改设计稿，再实现（设计稿第 7 节的模块划分、第 8 节的自检）。
   - 不论怎么答复都需要的两块：
     - 给 `arp::db::Database` 加逐行回调的参数化查询（只增不改）；
     - 从 `oracle_structure.sql` 生成 139 张表的表目录（`db/ghlxagc-scada/tools/` 下的生成脚本，带 `--check`）。
2. dbmaint 页面文字里的开发说明（备份页提示里的「数据泵作业」「回调」等）在实现第 2 项时一并改掉。

## 注意

- `qt/src/import/mapping_table_model.cpp:37` 有一条既有的 `-Wparentheses` 警告，没动。
- hisstore 的关系库后端用双引号包标识符，MySQL 缺省不认（要反引号或 `ANSI_QUOTES`），属性能分道，记在这里供对方参考。
- 改动了界面分道的 `qt/src/studio/src/studio_check.cpp` 两处，只是让断言跟着合成库的新编号走（见 `4937456`）。
