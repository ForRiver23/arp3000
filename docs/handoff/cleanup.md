# 分道 cleanup 交接（lane/cleanup）

基线：`lane/l6-ui` 79a7cfd。本分道已快进到该提交（没有合并提交），之后的提交在 `lane/cleanup` 上，未 push。

## 实时数据窗口已改派数据分道

以下两件不再由本分道做，归数据分道（它正在做实时窗口接真实数据和对点页）。本分道不碰 `qt/src/realtime/` 和 `qt/src/client/` 的实时数据窗口。

- **对点页**（实时数据窗口第七页「对点」，按装置列全部遥测、遥信、遥脉点，最近时标和值，「已对」勾选和备注存本机设置，按装置导出 CSV）。挂接点给数据分道参考：`RealtimePage` 的 `tabs_` 末尾加页；`tabCount()` 会变成 7，realtime 自检和 client_check 里按六页写的循环要改成按表页数（`tableTabCount()`，六）循环。
- **实时六页接入 LiveDataSource**：实时数据窗口仍用 `MemoryStore` 的样例数据，只有主接线图和告警流读实时库断面。人工置数真实下发到实时库，但窗口里的数值不随断面变。接入做法是让 `MemoryStore` 或模型从 `LiveDataSource` 取行。

## 已完成提交

界面文字清扫（早期，已合入 l6-ui 的 c91a8db）：62a80ef canvas、0d91394 client、43cce63 commcfg、42dd28a dbcfg、11f125f dbmaint、4bf7643 draw、be7bead import、506f50f realtime、d3a80bf report、5af2629 studio。

本分道早期新增：c8a2329 realtime 监视页默认列与颜色；68ee5c2 client 配置库连接交给报表页、自动打印只在本机设置打开时启动；20419e2 人工置数（右键置数、取消置数、封锁、解除封锁，拒绝原因读回状态栏）。

上一轮（基于 964bd7f）：

- b181bc8 `import/mapping_table_model.cpp`：角色判断的 `&&` 加括号，消除 `-Wparentheses`，逻辑不变。
- d8cab34 `draw/db_session.h/.cpp`：删除没有调用方的 `set_session_factory` 及工厂类型，`open_session()` 行为不变。
- 59bdd49 `dbsync`：删除没有调用方的 `MemoryVersionChannel::nodeId()`，连同仅为它保存的成员和构造参数（`memory_once.cpp` 改为无参构造），以及 `SyncEngine::lastReport()`。
- c33093d `report/src/report_auto_printer.cpp`：运行报表出错（`ReportRunEngine::run` 返回错误）时不打印、不存档，界面给「自动打印失败：计算出错」，底层原文写进日志。`print_check` 核对。
- d92357d `report/src/report_auto_printer.cpp`：报表清单读取失败时 `reportFailed` 发一次（编号为 0），连续失败不重复发，读取成功后复位。`print_check` 核对。
- ec9ac52 本交接文档更新。

规范化整理（基于 79a7cfd，按 `python3 qt/tools/check-conventions.py` 报的旧代码问题，每类一个提交）：

- 8ba5f35 realtime 两处 QTextStream 输出前设 UTF-8：`realtime_self_check.cpp` 的 `out`，以及 `demo/main.cpp` 的截图失败输出。
- 8f5fc76 `canvas`、`realtime` 的 `cmake_minimum_required` 从 3.5 提到 3.10（draw 未动）。
- 0c84fcc 去掉源文件名的 arp_ 前缀（`git mv`）：`operate/db/src/arp_db_{dameng,mysql,oracle,sqlite}.cpp` → `db_{dameng,mysql,oracle,sqlite}.cpp`；`acquire/arp_acquire.cpp` → `acquire_tables.cpp`（该文件没有类，只定义库名常量，取它引用的主头文件名）。CMake 目标名不变，`arp_add_sql_driver` 的源名参数和 acquire 的源列表同步改。

check-conventions 现在只剩 draw 的 16 项（cmake 最低版本 1、头文件守卫 10、全局命名空间里的类 4、setStyleSheet 1）。draw 按 ROADMAP 退役，不改。

## 验证（上一轮实际跑过）

- `ctest -R report`：6/6 通过（report_formula、report_store、report_run、report_page、report_export、report_print）。`report_print` 共 35 项核对通过，其中新增的计算出错与清单读取失败共 6 项。
- 另跑过：import_sqlite 1/1；draw_writeback 1/1（`draw_smoke` 在 CMake 里仍是 Disabled，手动运行 `arp_draw_demo --smoke` 输出「界面通过」）；dbsync_memory、dbmodify_sync、standby_selftest、standby_pair、standby_sync 共 5/5；client_check 1/1。
- 没有跑整套 ctest。

## 验证（规范化整理，实际跑过）

- `ctest -R 'canvas|realtime'`：12/12 通过（canvas_editor、canvas_station、canvas_palette、canvas_voltage、canvas_repaint_100/125/150/175、realtime_check、realtime_live、realtime_window_live）。
- `arp_realtime_demo --check` 输出的中文是 UTF-8 字节。
- `ctest -R 'db_|acquire|operate'` 第一次：10/12。`operate_modify` 是 Not Run（目标没编），`rtdb_term` 失败，输出 `FAIL graceful: running host segment is attachable actual=8 expected=0`（WriteStatus 8 是 kBadLayout）。做了一次增量整树构建后，`ctest -R 'rtdb_term|operate_modify|operate_users'` 3/3 通过。推断是合并 l6-ui 后旧的 rtdb 对象没有重编，未逐个确认根因。合并后遇到这类布局错误，先整树重编再判断。
- 整树构建和整套 ctest 没有在本分道跑完（主线合入时跑）。

## 第 3～6 项结论

**死代码（dbsync、dbmodify）**

- 删除的见上面 d8cab34、59bdd49。
- dbmodify：没有发现死函数、死成员或死分支。
- core、launcher、qt/tools：早前检查，没有可删的。
- 没有注释掉的代码。`memory_once.cpp` 与 `sync_check.cpp` 的标准输出是自检结果，保留。
- 方法：统计 dbsync、dbmodify 定义的标识符在整个 qt 树里的出现次数，逐个核对调用点（跨模块调用在 standby、canvas、import 里）；再用 `-Wunused-function` 编译全部源文件。没有做整树链接级的 `nm` 对照。

**内存传输「未打开」（`front/src/memory_byte_transport.cpp:47`）**

- 不在界面上显示。传递路径是 `setErrorText` 发 `errorOccurred`，经 `SessionDriver::transportError`、`PortChannel::onDriverTransportError` 进 `logError`，写的是 arp_front 的标准错误日志。报文监视、状态栏、对话框都不接这条信号。
- `MemoryByteTransport` 只在 front 自检里用到（serial_check、iec103_check、iec103_link_check、link_quality_check），产品程序不用。未改。

**报表自动打印失败（`report/src/report_auto_printer.cpp`）**

- 界面文字已经是业务说法，由 8e8f4ad 完成。底层原文只写 `qWarning`（`logFailure`）。
- 计算出错与打印失败一样不算打过，下次检查再试（与 README「不重打」一致）。因此同一期每个定时周期都会重试，失败时每次发一句同样的业务说法。是否改成只提示一次，待主线定。
- 清单读取失败：`reportFailed(0, ...)` 发一次，见 d92357d。

**告警级别 0/1/2（只记录，未改，归 realtime 分道）**

- `client/src/alarm_feed.h:24-26`：`const int kSignalTypeAccident = 0`、`kSignalTypeForecast = 1`、`kSignalTypeNotice = 2`，注释写着「数值暂定，待现场确认」。
- `realtime/realtime_table_model.cpp:28-30`：同名的 `const qint64` 常量，取值相同。
- 两处类型不同，定义位置也不同。client 那份被 `alarm_feed.cpp:80-86` 与 `client_check.cpp:242-244` 使用；realtime 那份被 `realtime_table_model.cpp:58-68` 与 `559-568` 使用。

## 遗留清单（交主线）

1. 实时表头文字仍是「质量状态」「越限标志」「告警信号类型」等，规范用的是「品质」「越限」「告警级别」，待定。
2. 「调试工具」菜单（client）保留，待定。
3. 功能缺口：导入、导出、备份、恢复在本构建里仍是回调桩，界面写「暂不可用」。
4. en_US.ts / zh_CN.ts 没有 lupdate，改过的源串在英文界面回退中文。
5. 告警级别常量在 client 与 realtime 各定义一份（见上），需要一个两边都能依赖的位置；取值本身待现场确认。
6. 品质位：`quality.h` 没有「通讯中断」位，canvas 的 mock 用 STATUS=1 表示通讯中断，与 quality.h 的溢出位冲突。
7. 计算量页：RTCALCULATION 没有名称、值、品质、时标、间隔列，默认列未改。
8. 悬浮限值的小数位沿用显示格式（最多 3 位，去尾零），没有取点的小数位字段。
9. 遥信 REALVALUE 的 0/1/2 对应分/合/不定，是按单点约定推的。
10. 实时值单位、间隔名称目前只来自样例字典，实时库里没有名称；接入配置后再接。
11. HTOPERATIONLOG 序号列是 LOCALID：scada README 写的 OPERATIONID 在 `oracle_structure.sql` 里不存在，结果按 LOCALID 取（`RtdbManualPort::resultSince`），README 需要改。
12. 报表计算出错时同一期每个定时周期重试、每次发一句（见上），是否只提示一次待定。
13. `canvas/src/sld_refresher.cpp:87-88` 有 `QSet::toList` 弃用警告，属于 canvas 分道。
14. `scada/tests/process_check.cpp` 有 8 条 `-Wmissing-field-initializers`（`DigitalValue::unacked`、`AnalogValue::BREAKLIMIT`），归性能分道，本分道未改。
15. check-conventions 剩 draw 的 16 项，draw 按 ROADMAP 退役，不改。

## 格式化

仓库 `.clang-format` 写的是 Attach 大括号，模块现有写法是函数 Allman、二元运算符行首、`} // namespace` 单空格。按 CLAUDE.md 的优先级（模块现有写法 > 本文件），格式化时用临时覆盖配置（`BreakBeforeBraces: Custom`，只有函数换行；`BreakBeforeBinaryOperators: NonAssignment`；`SpacesBeforeTrailingComments: 1`），只改自己改动的行。覆盖配置在 scratchpad，不在仓库。客户端模块的 `&&` 续行是行尾写法，这里没有套用格式化。
