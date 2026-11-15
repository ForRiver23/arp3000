# 交接：数据配置分道 L3（`lane/data`）

2026-11-14。基线 `lane/l6-ui` 964bd7f（已合入）。工作树 `/home/user/arp3000-wt/data`。不用 `git stash`（各工作树共用）。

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

## 2026-11-14 第二轮（基线 964bd7f）

| 提交 | 内容 |
| --- | --- |
| `203b316` | 数据库维护的导入、导出、备份恢复三页接新面板（原补丁 data-dbmaint-pages.patch，补丁文件已删） |
| `10e1536` | arp_config：`loadCalculations`（RTCALCULATION）、`loadValueUnits`（STDVALUNIT）、`columnValue` 按列名取一列；`config_load` 核对 |
| `d5ee947` | 实时数据窗口接真实数据路径：点表目录经 arp_config 从配置库装，值、品质、时标、越限、未确认每秒从 `LiveDataSource` 批量读（新加 `powerBatch`），越限记录按 LOCALID 增量读；客户端把配置库连接和 `m_live` 传进去；ctest `realtime_window_live`（起 arp_rtdbmng，SIGTERM 收尾） |
| `d311d45` | 实时数据窗口第七页「对点」：按装置列遥测、遥信、遥脉，「已对」和备注存本机设置，按装置导出 UTF-8 CSV；`realtime_check`、`client_check` 改为六张表加对点 |
| `ad01f89` | 设计稿 `docs/data/online-modify.md`：五张版本表各列怎么填，待用户提供的格式和取值 |
| `ebb62c1` | 在线修改统一提交入口 `arp_operate_modify`（`qt/src/operate/modify`）；canvas 删掉 `CanvasVersionChannel`，画面页 `PictureRepository` 和 dbmaint 系统参数写回经入口提交，dbmaint 不再手改 DBMODIFYVERSION；ctest `operate_modify`（`DbModifyServer::applySync` 核对节点装得进） |

## 2026-11-14 第三轮（基线 d3a08fd）

| 提交 | 内容 |
| --- | --- |
| `5abc018` | studio `StudioStore` 每次保存（单次增删改或一个批量）一个事务、一个版本（经 `arp_operate_modify`）；失败整次回滚、不记版本、缓存重读；`studio_sqlite` 核对 |
| `c1f1b14` | arp_config `loadFunctions`（FUNCTABLE）；`config_load` 核对 |
| `f741e32` | 合成库离线间隔的点品质改成无效位 0x80；`studio_sqlite` 核对该间隔在合成主接线图上正好显示通讯中断 |

## 2026-11-15 第四轮（基线 183632b）

| 提交 | 内容 |
| --- | --- |
| `d9da87f` | arp_db `Database::loadFromConfig`、`libraryPath`；hisstore 查询工作线程不再写临时配置文件 |
| `e029bb5` | 导入内置示例按各表必填列重做 |
| `d945e63` | 导入只写目标表有的列，校验提示「这些列不导入」；表目录加「有没有缺省值」（结构版本不变） |
| `9cb6e8b` | 导入校验按目标表查主键、必填列、数值列，定位到行和列 |
| `383ba09` | `import_sqlite` 用内置示例真的导入一次并核对 |

导入的列映射页只显示，不改行里的列名（导入按源列名写）；要不要让映射真正生效待定。

可以接着做：

- 性能分道的 `scada/src/calc_config_source.cpp` 可改用 `ConfigLoader::loadFunctions`、`loadCalculations`（arp_rtcalc 要链 arp_config）。
- draw 没改（只有内存会话，按 ROADMAP 退役）。
- 设计稿第 6 节等用户：CONTENTBEFORE/CONTENTAFTER 格式、表号、MODIFYTYPE/DBTYPE/INDEXTYPE、SAVEHISTORY 含义。
- 性能分道：节点运行中周期读库里的新版本（设计稿第 7 节）。

## 未在真库验证

MySQL、Oracle、达梦的会话设置、日期参数、大二进制绑定、只读事务，详见 `qt/src/dbmaint/archive/README.md` 末节。

## 可以接着做

- 界面分道可按 `docs/ui` 的规范再调三个面板的版面。现在是表单加按钮加表格的简单版面，零 QSS。
- 恢复、导入的行写入是逐条 `INSERT`。网络库上大量历史数据恢复较慢，以后可在 ABI 加批量执行。
- `qt/src/import/mapping_table_model.cpp:37` 有一条既有的 `-Wparentheses` 警告，没动。
