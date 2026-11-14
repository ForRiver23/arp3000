# 分道 cleanup 交接（lane/cleanup）

基于 `lane/l6-ui` e006751（已合入）。

## 已完成提交

界面文字清扫（只改 tr() 与包装函数里的界面字符串，每个模块一个提交，已合入 l6-ui 的 c91a8db）：

- 62a80ef canvas
- 0d91394 client
- 43cce63 commcfg
- 42dd28a dbcfg
- 11f125f dbmaint（含自检断言）
- 4bf7643 draw
- be7bead import
- 506f50f realtime（信号表 → 信号类别，提示文字）
- d3a80bf report（含自检断言）
- 5af2629 studio（夹具「合成」改「示例」，去掉 README 指向和表名说明）

本分道新增：

- c8a2329 realtime：监视页默认列、品质与信号颜色、限值悬浮提示；自检里的队列死循环改为按入队位置取到自己的项。原工作稿已应用并删除（见提交内容）。
- 68ee5c2 client：配置库连接交给报表页，自动打印只在本机 `report/autoPrint` 打开时启动；`client_check` 补核对。

验证：整树编过；整套 ctest 95/95 通过（`draw_smoke` 原本 Disabled）。

## 剩余任务

3. 实时数据窗口人工置数、取消置数、封锁、解除封锁、只看置数/封锁点过滤：等主线通知性能分道的置数命令接口合入后再做。
4. 对点工具：等同一接口后再做。
5. 死代码清理，范围已缩小（见下）。

## 死代码清理：范围与结果

新范围（数据配置分道接管 operate、dbmaint、config、dbcfg、import、model、acquire；commcfg、proto_page 归协议分道）：

- core、launcher、qt/tools：已检查，没有可删的函数、文件、调试输出或注释掉的代码。
- draw：只列清单，不删。候选：`arp_db::set_session_factory`（db_session.h/.cpp），全树没有调用方，`open_session()` 直接回退到 `MemorySession`。
- dbsync、dbmodify：原清单里有，但新范围的说明没有提到。未检查，待主线确认。

检查方法：目标库和目标文件的 `nm` 符号表对照全部已编译对象的未定义引用，再逐个在源码里 grep 核实（同一翻译单元内的调用不会出现在未定义引用里，所以必须人工核实）。本机没有 libclang 的 Python 绑定，`xref/xref.py` 不在仓库也不在 scratchpad，没有用它。

## 交主线定的清单

1. 实时表头文字仍是「质量状态」「越限标志」「告警信号类型」等，规范用的是「品质」「越限」「告警级别」，待定。
2. 「调试工具」菜单（client）保留，待定。
3. `front/src/memory_byte_transport.cpp` 的「内存传输未打开」未改，是否界面可见待定。
4. `draw` 的 smoke 自检字符串未改。
5. 功能缺口：导入、导出、备份、恢复在本构建里仍是回调桩，界面写「暂不可用」。
6. en_US.ts / zh_CN.ts 没有 lupdate，改过的源串在英文界面回退中文。
7. 告警级别取值 0/1/2 对应事故/预告/告知，暂定，与 client/src/alarm_feed.h 重复定义（realtime 不能依赖 client）。
8. 品质位：`quality.h` 没有「通讯中断」位，canvas 的 mock 用 STATUS=1 表示通讯中断，与 quality.h 的溢出位冲突。
9. 计算量页：RTCALCULATION 没有名称、值、品质、时标、间隔列，默认列未改。
10. 悬浮限值的小数位：沿用显示格式（最多 3 位，去尾零），没有取点的小数位字段。
11. 遥信 REALVALUE 的 0/1/2 对应分/合/不定，是按单点约定推的。
12. 实时值单位、间隔名称目前只来自样例字典，实时库里没有名称；接入配置后再接。
13. 报表自动打印失败的文字带 ReportAutoPrinter 传来的错误原文，可能含底层数据库报错；报表模块不在本分道目录，未改。

## 格式化

仓库 `.clang-format` 写的是 Attach 大括号，模块现有写法是函数 Allman、二元运算符行首、`} // namespace` 单空格。按 CLAUDE.md 的优先级（模块现有写法 > 本文件），格式化时用临时覆盖配置（`BreakBeforeBraces: Custom`，只有函数换行；`BreakBeforeBinaryOperators: NonAssignment`；`SpacesBeforeTrailingComments: 1`），只改自己改动的行。覆盖配置在 scratchpad，不在仓库。客户端模块的 `&&` 续行是行尾写法，这里没有套用格式化。
