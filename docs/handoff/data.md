# 交接：数据配置分道 L3（`lane/data`）

2026-11-14。基线 `lane/l6-ui` 6bb0588（已合入）。工作树 `/home/user/arp3000-wt/data`。不用 `git stash`（各工作树共用）。

## 已完成

| 提交 | 内容 |
| --- | --- |
| `766b624` | arp_db ABI 版本 3：事务（开始、提交、回滚）与带受影响行数的执行；`arp/db/transaction.h` 守卫；ctest `db_transaction` |
| `44f5257` | `Database::queryEach` 逐行回调的参数化查询 |
| `4668f44` | 驱动连接名按进程唯一，多个 `Database` 可同时打开；`db_sqlite` 核对 |
| `baea4ee` | arp_config 装载 ARPSET |
| `4937456` | 组态工具合成库与 canvas 示例画面同一套点，`studio_sqlite` 逐点核对 |
| `ae21148` | 备份设计稿 `docs/data/backup-design.md`，用户 2026-11-14 按建议全部确认 |
| `3c77a0a`、`45f2644` | `arp_dbmaint_archive`：表目录（`db/ghlxagc-scada/tools/build_catalog.py` 生成）、容器、备份恢复、数据包、CSV、业务名称；ctest `dbmaint_archive` |
| `01137b0` | 命令行 `arp_dbarchive`；ctest `dbmaint_dbarchive` |

## 未提交：数据库维护页接入（补丁 `docs/handoff/data-dbmaint-pages.patch`）

用量不够时停下，没提交，存成补丁。基于 6bb0588。在 `qt/src` 上一级（仓库根）执行：

```
git apply --index docs/handoff/data-dbmaint-pages.patch
```

补丁内容：

- 「配置库导入」「配置库导出」「备份恢复」三页换成新面板 `import_panel.*`、`export_panel.*`、`backup_panel.*`：
  - 用宿主给的连接，`DbMaintWindow::setDatabase`，`dbmaint_page.cpp` 传 `context->database()`；
  - 在界面线程里运行，期间弹模态进度框 `archive_runner.*`；
  - 窗口有后台任务时经 `setBusy` 关掉面板操作。
- 删掉：
  - 旧的 `MaintenanceHooks` 空壳（`dbmaint_hooks.*` 删掉，`ProgressSink` 移到 `dbmaint_progress.h`）；
  - 工作线程里的导入、导出、备份槽；
  - `dbmaint_service` 和 `dbmaint_sql` 里只有旧导入导出用的函数；
  - `ISA300BAK` 的表规格和示例数据。
- 新增：
  - `DbMaintStyle::title/hint/result/button/showResult`；
  - `package_service.h` 的 `loadSites`；
  - `qt/src/dbmaint/README.md`。
- 自检：
  - `dbmaint_selfcheck` 核对没接库时三页操作不可用；
  - `dbmaint_sqlite` 核对接库后导出页列出厂站、导出和备份可用。

已验证：

- 打补丁、整树重编通过，没有新警告；
- 加 `setBusy` 之前跑过：`dbmaint_selfcheck`、`dbmaint_sqlite`、`dbmaint_archive`、`dbmaint_dbarchive`、`maint_frame`、`maint_layout_*`（6 个）都通过；
- 加 `setBusy` 之后只编过，整树 ctest 没跑完就停了。

续做：打补丁 → 整树编 → `QT_QPA_PLATFORM=offscreen ctest -j2 --timeout 400` → 提交 → 发主线。

## 未在真库验证

MySQL、Oracle、达梦的会话设置、日期参数、大二进制绑定、只读事务，详见 `qt/src/dbmaint/archive/README.md` 末节。

## 可以接着做

- 界面分道可按 `docs/ui` 的规范再调三个面板的版面。现在是表单加按钮加表格的简单版面，零 QSS。
- 恢复、导入的行写入是逐条 `INSERT`。网络库上大量历史数据恢复较慢，以后可在 ABI 加批量执行。
- `qt/src/import/mapping_table_model.cpp:37` 有一条既有的 `-Wparentheses` 警告，没动。
