# 分道 cleanup 交接（lane/cleanup）

基于 `lane/l6-ui` b532e8a（已含 cleanup 的界面文字提交）。

## 已完成提交

界面文字清扫（只改 tr() 与包装函数里的界面字符串，不改逻辑，每个模块一个提交，已合入 l6-ui 的 c91a8db）：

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

验证：整树编过；`arp_realtime_demo --check` 与 ctest 在界面清扫时 88 项全过（开 ARP_BUILD_DEMOS；draw_smoke 原有 Disabled）。
基线说明：任务书写 76 项，本树关闭演示时 ctest 为 77 项，全部通过。

## 进行中（未提交）

实时数据颜色与列（任务书 "实时数据限值改为悬浮" 扩大版）。

- 工作稿：`docs/handoff/cleanup-realtime-wip.patch`（在 b532e8a 上 `git apply` 即可）。
- 已做：列的默认可见（遥测、遥信、遥脉）；表头右键勾选并存 QSettings；限值列悬浮提示；品质标签与颜色；遥信合/分/不定颜色；越限标签；告警级别颜色；间隔名称与量纲名称查找（示例字典）；binding_model 提示改用业务名称。
- 状态：`arp_realtime` 库和 `arp_realtime_demo` 编得过；`arp_realtime_demo --check` 运行超过 120 秒未结束（卡住原因未查到）。查过 `MemoryStore::pump` 的排空逻辑，不是它。
- 未提交前已把 realtime 目录还原到 b532e8a；工作稿保留在上面的 patch 里。

## 剩余任务（按顺序）

1. 实时数据颜色与列：先找出 `--check` 卡住的位置（可能在 `checkMonitorView` 或 `checkWindow` 后段），修好后跑整套 ctest，再提交。
2. 客户端接报表：`qt/src/client/src/task_bar.cpp` 里 `new arp::report::ReportPage` 之后调 `setDatabase`（客户端已打开的配置库连接，没有就不调）；按 `qt/src/report/README.md` 的接入代码在客户端承载 `ReportAutoPrinter`，只在本机设置 `report/autoPrint` 打开时启动。自检放在 `client_check`：报表页拿到库连接、自动打印只在设置打开时启动。
3. 实时数据窗口人工置数、取消置数、封锁、解除封锁、只看置数/封锁点过滤：等主线通知性能分道的置数命令接口合入后再做。
4. 对点工具：等同一接口后再做。
5. 死代码清理（ROADMAP 里的模块，见任务书范围）：未开始提交。

## 交主线定的清单

1. `binding_model.cpp` 之外，`realtime_table_model` 表头提示改为业务名称（已在工作稿中）。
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

## 死代码清理的做法（续做参考）

- libclang 交叉引用工具和脚本在 scratchpad（`xref/xref.py`、`xref/report.py`），不在仓库里。第一版结果是 3614 个候选，过滤后约 2058；修正了 resource-dir 后需要在当前树上重跑。
- 编译器未用告警（`-Wunused*`）对 in-scope 文件跑过一遍，结果为零。
- 调试输出（qDebug 等）和 `#if 0`、注释掉的代码：扫过，in-scope 没有可删的生产代码，命中的都是 CLI 和自检输出。
- 删之前要在整个 qt/ 树搜字符串引用（自检可能用字符串查找），并看 Windows 分支。

## 续做第一步

```
cd /home/user/arp3000-wt/cleanup
git apply docs/handoff/cleanup-realtime-wip.patch
cmake --build <构建目录> --target arp_realtime_demo -j2
timeout 120 QT_QPA_PLATFORM=offscreen <构建目录>/src/realtime/arp_realtime_demo --check
```

先看卡在哪一段，再改。
