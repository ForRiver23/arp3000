# arp_canvas 翻译

与 studio 壳共用 Qt5 Linguist 工作流。源字符串使用 `tr()`（`QObject` 子类）或 `arp::canvas::canvasTr()`（翻译域 `arp_canvas`）。

- `arp_canvas_zh.ts`：简体中文
- `arp_canvas_en.ts`：英文

更新词条（在 `qt/src/canvas` 目录）：

```bash
lupdate . -ts i18n/arp_canvas_zh.ts i18n/arp_canvas_en.ts
linguist i18n/arp_canvas_en.ts
lrelease i18n/arp_canvas_en.ts -qm i18n/arp_canvas_en.qm
```

本模块不实现语言切换；由 studio 主程序加载 `.qm`。
