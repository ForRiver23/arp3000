# arp_run_demo（主程序）

日期：2026-11-10（Asia/Shanghai）

## 信息架构

- 启动即进入「主接线图」，没有 Studio 壳，也没有启动前登录框。
- 有未复归告警时自动打开「告警窗口」；底栏「告警」仅在此时上色，并叠中文状态词。
- 登录在底栏。未登录时「菜单」保持可点，「画面编辑」保持可见、可点；点它会提示「请先从底栏登录后再打开画面编辑。」，不打开编辑窗。「退出登录」在登录前禁用。登录后「菜单 → 画面编辑」打开编辑窗。
- 画面编辑是树内 `qt/src/draw` 的 `QuickEditWindow`。保存文案是「保存写回」。宿主不打开 `CanvasWindow`。
- 主接线图只读展示用树内 `qt/src/canvas` 的 `WiringCanvasView` / `WiringScene` / `MockCanvasData`。
- 实时六页（遥测｜遥信｜遥脉｜遥控｜计算｜越限）由底栏「实时数据」打开，来自树内 `qt/src/realtime`。历史存储、计算引擎只在底栏标明「后台运行」。

## 实现约束

- Qt5 Widgets，浅色 Fusion + QPalette + 字号/边距。宿主不调用 `setStyleSheet`，不加载 `.qss`，不调用 `draw_style::apply()`。
- 中文界面用 `tr()` 中文源串。C++11。
- CMake 链接树内 `arp_canvas`、`arp_draw`、`arp_realtime`。没有沙箱绝对路径。目标名仍是 `arp_run_demo`。

## 本波未做

- 未把 Studio 壳当作主程序，也没有改成深色主题。
- 报表编辑器、历史库和计算引擎的独立界面后置。
- 树内实时页仍自带模块样式表（该页自检要读这段文案）。宿主不追加样式表。`--check` 拒绝应用、主窗、编辑窗和实时窗口壳上的样式表。
