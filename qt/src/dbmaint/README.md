# arp_dbmaint：数据库维护

系统维护程序 `arp_maint` 里的「数据库维护」页。宿主见 [qt/src/maint/README.md](../maint/README.md)；本模块的 `arp_dbmaint_studio` 注册 `maint.dbmaint`。

窗口（`DbMaintWindow`）里只有下面六项的页栈，没有自己的导航和连接栏（用户 2026-11-26 截图「优化界面设计」）：宿主左边配置导航「数据库维护」下的六个节点带定位键（`import`、`export`、`upgrade`、`backup`、`cleanup`、`history`，`DbMaintWindow::pageKeys`）打开这一页，经 `focusObject` → `selectPage` 切过去；连接由宿主给（`setSession`、`setDatabase`）。每项从上到下是标题、说明、表单、按钮、表格、结果：表单放在限宽的一栏里（`DbMaintStyle::column`，约 40 个汉字），说明和结果按页宽换行，表格占满页宽；导出页只显示当前方式要填的几行，类别是三列勾选框；后台任务（版本、清理、历史记录）的进度条和「取消」只在任务进行时出现。

## 页面

| 页 | 做什么 | 实现 |
| --- | --- | --- |
| 配置库导入 | 数据包或单表表格文件，先预览，再按冲突处理导入，一次做完，失败回滚 | `import_panel.*` → `arp_dbmaint_archive` |
| 配置库导出 | 单表表格文件，或按类别、按厂站、模板打成数据包 | `export_panel.*` → `arp_dbmaint_archive` |
| 版本升级 | 改 `SYSINFOTABLE` 的配置版本、更新时间；接库时经在线修改统一入口（`arp_operate_modify`）提交，数据与版本记录同一事务。`DBMODIFYVERSION` 只读显示，由统一入口维护（docs/data/online-modify.md） | `dbmaint_service.*`（后台线程） |
| 备份恢复 | 备份到备份目录，列出、校验备份文件，恢复（恢复前强制自动备份） | `backup_panel.*` → `arp_dbmaint_archive` |
| 历史清理 | 按 `SYSINFOTABLE.HISTORYDATASTOREYEAR` 预览并删除过期的历史与日志 | `dbmaint_service.*`（后台线程） |
| 历史记录 | 只读查看历史与日志表 | `dbmaint_service.*`（后台线程） |

### 导入、导出、备份、恢复

做法见 [archive/README.md](archive/README.md) 和 [docs/data/backup-design.md](../../../docs/data/backup-design.md)。

- 这四项用宿主给的配置库连接（`DbMaintWindow::setDatabase`），在界面线程里运行。
  - Qt 的数据库连接只能在打开它的线程里用；
  - 运行期间弹出模态进度框（`archive_runner.*`），「取消」后操作回滚；
  - 没接配置库时这几项不可用，备份文件仍可列出和校验。
- 界面上只写业务名称（`arp/dbmaint/table_titles.h`），不写表名、列名。

### 备份目录

备份目录按用户记在本机设置里（`QSettings` 的 `dbmaint/backupDirectory`），不写库、不进仓库。

## 对应的表

- **版本、清理与历史记录**：只读写 `dbmaint_schema.cpp` 列出的表；
- **导入导出、备份恢复**：经 `arp_dbmaint_archive` 的表目录，可以覆盖全部 142 张业务表；
- **`ISA300BAK`**：Oracle 数据泵的作业表，四套建库脚本都没有它，本模块不再读写（用户 2026-11-14 确认）。

## 目标

| 目标 | 说明 |
| --- | --- |
| `arp_dbmaint` | 静态库：窗口、页面、后台任务 |
| `arp_dbmaint_studio` | 「数据库维护」页的注册，由 `arp_maint` 链接 |
| `arp_dbmaint_archive`、`arp_dbarchive` | 见 [archive/README.md](archive/README.md) |
| `arp_dbmaint_flow_check` | 自检：ctest `dbmaint_selfcheck`（内存示例；界面部分查没有自己的导航和连接栏、六项的键和页对得上、按键切换、表单限宽、空闲时不显示进度条、导出页按方式只显示要填的行、窗口缩小后能滚动）、`dbmaint_sqlite`（SQLite 临时库，含导出页接库后列出厂站） |
