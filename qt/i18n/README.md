# 界面语言

组态工具及共享界面模块的可见文字用简体中文做 `tr()` 源文。没有装上译文时，界面就是这些中文源文，不依赖 `.qm`。

`arp3000_zh_CN.qm` 不作为中文的显示路径。只有切到英文（`en_US`），并且找得到 `arp3000_en_US.qm` 时，才装上这一份可选英文目录。找不到时留在中文，不把语言记成英文。

## 目录

- `qt/i18n/arp3000_zh_CN.ts` / `arp3000_zh_CN.qm`：与中文源文相同，程序不靠它显示中文
- `qt/i18n/arp3000_en_US.ts` / `arp3000_en_US.qm`：可选英文

`StudioI18n` 找英文目录的顺序：可执行文件旁的 `i18n`、可执行文件所在目录，再从当前目录和可执行文件目录向上最多 8 层找 `qt/i18n`。

## Qt 自带文字

选颜色、选文件、「确定」「取消」这类 Qt 库自己的英文不在上面的 `arp3000_*.qm` 里。它们的中文是 Qt 的译文 `qtbase_zh_CN.qm`，由 `arp::ui::QtTranslation` 装载（见 `qt/src/ui/README.md`「Qt 自带文字的中文」）。两份目录各管各的：`arp_studio` 切到英文时卸下 Qt 的中文译文、装上 `arp3000_en_US.qm`，切回中文时反过来；`arp_client`、`arp_maint` 等其余界面程序启动时直接调用 `arp::ui::QtTranslation::install`。

## 切换

`arp_studio` 启动时调用 `arp::studio::StudioI18n::install`，从 `QSettings` 读取语言设置：组织名 `arp3000`，应用名 `arp_studio`，键 `ui/language`，值为 `zh_CN` 或 `en_US`，默认 `zh_CN`。不写 SQL，也不建语言表。当前组态工具界面未提供菜单入口切换语言（如需英文界面，可在对应 `QSettings` 中设置 `ui/language=en_US`，或通过 `StudioI18n::setLanguage` 切换）。

其它界面把字符串放进 `tr()` 或 `QCoreApplication::translate`，源串直接写中文。

更新目录（某个目录还不在这棵树里时，从命令里拿掉它）：

```
lupdate qt/src/studio qt/src/ui/include qt/src/ui/src qt/src/canvas/include qt/src/canvas/src qt/src/canvas/studio qt/src/commcfg/studio qt/src/symbols/include qt/src/symbols/src qt/src/operate/modify/include qt/src/operate/modify/src -ts qt/i18n/arp3000_zh_CN.ts qt/i18n/arp3000_en_US.ts -no-obsolete
lrelease qt/i18n/arp3000_zh_CN.ts -qm qt/i18n/arp3000_zh_CN.qm
lrelease qt/i18n/arp3000_en_US.ts -qm qt/i18n/arp3000_en_US.qm
```

`lupdate` 不会在每次编译时自动跑。配置构建 `arp_studio` 时如果找得到 `lrelease`，`arp_studio_translations` 目标会自动重新生成 `.qm` 到 `<构建目录>/generated/i18n/`，打包阶段再放到 `bin/i18n/`。

## 布局

中文和英文都用能画汉字的字体（文泉驿微米黑及后备字体）。间距只用 `QLayout`。不要给文字控件设固定宽度，避免英文变长后被裁掉。共享调色板、字体指标与控件细线风格统一在 `arp_ui`（`arp::ui::Palette`、`Metrics`、`Style`，零 QSS，见 `qt/src/ui/README.md`）。
