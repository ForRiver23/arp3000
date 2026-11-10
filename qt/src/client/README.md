# arp_run_demo（Bot 主程序路径）

日期：2026-11-10（Asia/Shanghai）

## 产品信息架构（已按房间最新口径落地）

- 启动即进入「主接线图」，没有 Studio 壳，也没有启动前登录框。
- 有未复归告警时自动打开「告警窗口」；底栏「告警」仅在此时上色，并叠中文状态词。
- 登录在底栏。登录后「菜单 → 画面编辑」才可打开组态/画面编辑（复用现有 `CanvasWindow`）。未登录直接编辑视为失败。
- 实时六页（遥测｜遥信｜遥脉｜遥控｜计算量｜越限告警）由底栏「实时数据」打开，不作为首页。历史存储、计算引擎仅在底栏标明「后台运行」。
- #25 仍冻 `285f98d`，不合 main，未走云代理。

## 实现约束

- 只用 Qt5 Widgets + Fusion + QPalette + 字号/边距；零 QSS，无 `setStyleSheet`，无 `.qss`，不套 StudioStyle / sharedChromeStyleSheet。
- 主接线图挂在现有 `WiringCanvasView` / `WiringScene` / `MockCanvasData` 上，只读展示（关闭拖放），编辑进独立窗口。
- 中文 `tr()` 源串，C++11。

## 本波未做

- 未把 Studio 壳当作主程序，也不再推进 studio 壳视觉改版。
- 报表编辑器、历史库/计算引擎的独立界面后置。
- 未并入 #25 / main。
