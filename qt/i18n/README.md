# 界面语言

维护壳的可见文字用中文做 `tr()` 源文。启动时用 `QTranslator` 加载 `qt/i18n` 里的目录。默认语言是 `zh_CN`，界面显示中文。`en_US` 只是语言切换用的英文译文。

## 目录

- `qt/i18n/arp3000_zh_CN.ts` / `arp3000_zh_CN.qm`
- `qt/i18n/arp3000_en_US.ts` / `arp3000_en_US.qm`

程序按这个顺序找 `.qm`：可执行文件旁的 `i18n`、可执行文件所在目录，再从当前目录和可执行文件目录向上找 `qt/i18n`。

## 切换

设置菜单里的语言一项写入 `QSettings`，组织名 `arp3000`，应用名 `studio`，键 `ui/language`，值为 `zh_CN` 或 `en_US`。不写 SQL，也不建语言表。

源文是中文，默认 `zh_CN`。`zh_CN` 的译文与中文源文相同。`en_US` 的译文是英文。其它界面线程用同一套目录，字符串放进 `tr()` 或 `QCoreApplication::translate`，不要写死在无法抽取的包装函数里。

更新目录：

```
lupdate qt/src/studio qt/src/proto_page qt/src/commcfg qt/src/dbcfg qt/src/dbmaint qt/src/realtime -ts qt/i18n/arp3000_zh_CN.ts qt/i18n/arp3000_en_US.ts
lrelease qt/i18n/arp3000_zh_CN.ts -qm qt/i18n/arp3000_zh_CN.qm
lrelease qt/i18n/arp3000_en_US.ts -qm qt/i18n/arp3000_en_US.qm
```

某个目录还不在这棵树里时，从命令里拿掉它。`lupdate` 不会在每次编译时自动跑。

## 布局

中文和英文都用能画汉字的字体（文泉驿微米黑及后备字体）。间距只用 `QLayout`。不要给文字控件设固定宽度，避免英文变长后被裁掉。共享颜色和表格外观在 `qt/src/studio` 的 `StudioStyle`。

## 挂载

报文监视、前置端口、数据库配置、数据库维护、实时数据只在导航里留挂载点。页面分别在 `arp_proto_page`、`arp_commcfg`、`arp_dbcfg`、`arp_dbmaint`、`arp_realtime`。库不在当前树里时，挂载点只显示说明，不在壳里再做一套页面。实时数据的六个页签不在壳里实现。
