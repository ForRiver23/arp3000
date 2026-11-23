# 界面语言

维护壳的可见文字用简体中文做 `tr()` 源文。没有装上译文时，界面就是这些中文源文，不依赖 `.qm`。

`arp3000_zh_CN.qm` 不作为中文的显示路径。只有设置里选了英文，并且找得到 `arp3000_en_US.qm` 时，才装上这一份可选英文目录。找不到时留在中文，不把语言记成英文。

## 目录

- `qt/i18n/arp3000_zh_CN.ts` / `arp3000_zh_CN.qm`：与中文源文相同，程序不靠它显示中文
- `qt/i18n/arp3000_en_US.ts` / `arp3000_en_US.qm`：可选英文

找英文目录的顺序：可执行文件旁的 `i18n`、可执行文件所在目录，再从当前目录和可执行文件目录向上找 `qt/i18n`。

## Qt 自带文字

选颜色、选文件、「确定」「取消」这类 Qt 库自己的英文不在上面的 `arp3000_*.qm` 里。它们的中文是 Qt 的译文 `qtbase_zh_CN.qm`，由 `arp::ui::QtTranslation` 装载（见 `qt/src/ui/README.md`「Qt 自带文字的中文」）。两份目录各管各的：组态工具切到英文时卸下 Qt 的中文译文、装上 `arp3000_en_US.qm`，切回中文时反过来。

## 切换

设置菜单里的语言一项写入 `QSettings`，组织名 `arp3000`，应用名 `studio`，键 `ui/language`，值为 `zh_CN` 或 `en_US`。默认 `zh_CN`。不写 SQL，也不建语言表。

其它界面把字符串放进 `tr()` 或 `QCoreApplication::translate`，源串直接写中文。

更新目录（某个目录还不在这棵树里时，从命令里拿掉它）：

```
lupdate qt/src/studio qt/src/ui/include qt/src/ui/src qt/src/canvas/include qt/src/canvas/src qt/src/canvas/studio qt/src/commcfg/studio qt/src/symbols/include qt/src/symbols/src qt/src/operate/modify/include qt/src/operate/modify/src -ts qt/i18n/arp3000_zh_CN.ts qt/i18n/arp3000_en_US.ts -no-obsolete
lrelease qt/i18n/arp3000_zh_CN.ts -qm qt/i18n/arp3000_zh_CN.qm
lrelease qt/i18n/arp3000_en_US.ts -qm qt/i18n/arp3000_en_US.qm
```

`lupdate` 不会在每次编译时自动跑。编译时如果找得到 `lrelease`，会重新打出 `.qm`。

## 布局

中文和英文都用能画汉字的字体（文泉驿微米黑及后备字体）。间距只用 `QLayout`。不要给文字控件设固定宽度，避免英文变长后被裁掉。共享颜色和表格外观在 `qt/src/studio` 的 `StudioStyle`。

## 挂载

报文监视、前置端口、数据库配置、数据库维护、实时数据只在导航里留挂载点。页面分别在 `arp_proto_page`、`arp_commcfg`、`arp_dbcfg`、`arp_dbmaint`、`arp_realtime`。库不在当前树里时，挂载点只显示说明，不在壳里再做一套页面。实时数据的六个页签不在壳里实现。
