# arp_ui（共享界面库）

所有界面模块共用的调色板、状态色、字号间距、图标、公共控件、页面注册和会话角色。零 QSS：不调用 `setStyleSheet`，不放 `.qss`。

## 对应的表

本库不读写任何表。角色映射见下文「登录角色」。

## 目标清单

- `arp_ui`：静态库，公开头文件在 `include/arp/ui/`。
- `arp_ui_palette_check`（ctest `ui_palette`）：核对调色板、状态色、会话、页面注册、行高、工具条图标、统一组件（状态色、按钮角色、文字角色、工具条），Qt 自带控件的细线画法（标准图标单色、两两不同、禁用变浅；复选框一圈细边、细线勾、部分选中一道横线，菜单里只画勾；数字框和单行输入框一样高、按钮在右边一格；滚动条、进度条平的、没有颜色和渐变；提示框白底），以及版面检查本身能查出放不下的控件。
- `arp_ui_session_check`（ctest `ui_session`）：登录共享通道。
- `arp_ui_icon_check`（ctest `ui_icons`）：全部界面图标和启动图标各边长的 PNG 齐全、读得出、边长对、带透明通道、有笔画，界面图标两两不同；`QIcon` 按原尺寸取图不缩放、中间尺寸由大一档缩小、禁用态变灰；启动图标四角透明、中心不透明；提交的启动图标 PNG 与原稿（`tests/app_icon_painter.cpp`）逐像素一致，提交的 `.ico` 与 PNG 一致。界面图标只用一种墨色、与原稿（`tests/icon_painter.cpp`）逐像素一致。另有 `--generate-png <icons 目录>`（按原稿重画全部界面图标的 PNG）、`--generate-app-png <icons/apps 目录>`（按原稿重画全部启动图标的 PNG）、`--export-ico <目录>`（从 PNG 生成 `.ico`）和 `--export-png <文件>`（全部图标的样张：各边长、24 像素禁用态，以及启动图标）。
- CMake 函数 `arp_ui_app_icon(<目标> <名字>)`：Windows 上把 `icons/apps/<名字>.ico` 编进可执行文件（资源 `IDI_ICON1`）。`qt/cmake/products.cmake` 的 `ARP_PRODUCT_ICONS` 给每个产品程序设了图标，模块里不用再调。

## 统一方法（各模块必须遵守）

界面上的颜色、字体、图标和常用控件只从本库取，模块里不再各写一套：

| 要做的事 | 用什么 | 不要再写 |
| --- | --- | --- |
| 程序配色 | `Palette::applyPaper(app)`：运行程序和组态工具都是纸面（白底黑字），画面画布另用黑底 | 模块自己的 `QPalette`、`setStyleSheet`、`.qss` |
| 字体字号 | `Metrics`（`applyPaper` 已设好应用字体） | 模块里的字体族列表和 `setPointSize` |
| 状态提示（告警、越下限、检修、通讯中断） | `StatusColors::apply(widget, tone, unrestored)`；表格模型用 `StatusColors::background/foreground(palette, …)` | 各模块的 tone 枚举和配色函数 |
| 状态灯 | `StatusColors::lamp(alarming)` | 模块里的红绿常量 |
| 主操作、次要操作、撤销按钮 | `CommandButton` 或 `CommandButton::applyRole(button, role)` | 按 role 属性写 QSS、各模块的按钮配色函数 |
| 分节标题、说明文字 | `TextRoles::apply(widget, TextRole::Title / Hint)` | QSS 的 `role` / `class` 选择器 |
| 工具条 | `ToolBar` + `Icons`：按钮只显示图标，悬停显示「文字 (快捷键)」，禁用的按钮悬停也显示 | `QToolBar` 加纯文字按钮、`QStyle::standardIcon` |
| 字体下拉框 | `FontBox::create`：弹出列表同普通下拉框，只写字体名 | 直接 `new QFontComboBox`（每项一个彩色「TT」图标） |
| 高 DPI | 建 `QApplication` 前调 `Metrics::prepareHighDpi()`：按系统缩放原样缩放（125% 就是 1.25 倍，150% 就是 1.5 倍） | 各自设 `AA_EnableHighDpiScaling`；Qt 5 缺省取整，150% 会按 200% 画 |
| 尺寸 | 按字体量（`fontMetrics`、`Metrics`），弹出窗口不超出屏幕 | 给文字控件写死像素宽度（`setMaximumWidth(72)` 之类） |
| 确认框 | `Notice::confirm` | 各写一个 `QMessageBox::question` |
| 改了就收不回的操作的确认框 | `Notice::confirmAction`（警告图标，按钮写动作，缺省取消） | `QMessageBox::question`（缺省按钮是「是」，回车就执行） |
| 选择窗的树筛选 | `TreeFilter::apply` | 选点窗、选设备窗各写一个 filterItem |
| 导出用的 CSV 文本 | `arp/ui/csv_text.h`（`csvField`、`csvLine`、`splitCsvLine`） | 历史查询、报表、点核对、通讯监视记录、组态各写一个 csvField |
| 版面检查 | `LayoutAudit::findProblems(window, screen)`；程序加 `--layout-check <宽x高>`，CMake 里 `arp_ui_add_layout_tests(<模块> <目标>)` 注册 1k/2k 各缩放的 ctest | 只靠截图目测 |

## 公开接口

- `Palette`：
  - `paperPalette()` / `applyPaper(app)`：统一的纸面调色板，覆盖全部角色和 Active / Inactive / Disabled 三组，设置 `Style` 和应用字体。提示框白底（同菜单，2026-11-26 起不用 Windows 的淡黄）；Qt 的提示框另取系统调色板，`apply` / `applyPaper` 同时用 `QToolTip::setPalette` 设成程序的。
  - `monitorPalette()` / `apply(app)`：深色调色板，保留给深色底的场合；`isPaper(palette)` 判断浅底还是深底，状态色、按钮角色、文字角色按它取对应的一组（图标只有纸面一套）。
  - `clockFace()` / `clockInk()`：运行任务栏时钟的黑底亮绿字（NS3000 样式）。
- `Style`：以 Fusion 为底的 `QProxyStyle`，`apply` / `applyPaper` 设置它。只改 Fusion 不合版式的画法：`QToolBox` 的分区标题画成整行平底，左边是和树一样的 + / − 方框（当前分区为 −），当前分区加粗，标题间只隔一条分隔线、不留布局间距（组态工具的配置导航）。下拉框按单行输入框画外框（同高、同边框和焦点色），右边一道细线折角当箭头，悬停铺浅的选中色（`docs/ui/studio-frame.md` 2.1「下拉框」）。树形视图（导航树和其它 `QTreeView`）的展开框是小方框里一个 + 或 −，分支是 1 像素点线，尺寸由 `Metrics::treeRowHeight` / `treeBoxSide` / `treeIndent` 按字高给出，导航树不画节点图标。`setClassicLook(true)`（只有组态工具打开）把上、下方向的页签画成 NS3000 的经典凸起页签（外圈轮廓、左上亮边、右边两道暗边，选中的高出一截、和页面连成一片），关闭按钮是细线叉，深选中色的树悬停只铺很浅的一层，表格格子里的字左右各留一个间距、格线深一档、有焦点的当前格白底加一圈细框；钢蓝选中色是 `Palette::classicSelection()`，组态工具用 `Palette::applyClassicSelection(app)` 设成整个程序的选中色（`docs/ui/studio-frame.md` 第 2 节「页签样子」）。
  - Qt 自带控件按界面图标的细线风格画（用户 2026-11-26「深入的检查一次ui与图标避免割裂 图标统一风格重新设计」，全部程序生效，`src/line_controls.h`、`src/line_glyphs.h`）：箭头一律是下拉框那种细线折角，大小随字高（数字框、工具按钮的下拉、子菜单、表头排序、滚动条两头、页签条滚动按钮）；复选框、表格格内的勾选是一个设备像素的方框加细线勾，部分选中是正中一道横线（同树的「−」），菜单里只画勾不画框；单选钮是一个像素的圆圈加实心圆点；数字框的外框同单行输入框、同高，右边一格上下两个折角；滚动条平底，滑块是灰色平块（悬停、拖动加深）；进度条白底细框、选中色平块（忙碌态仍是 Fusion 的动画）；分组框是一圈中灰细线；提示框白底深灰细框；分隔条平时只是一道空隙，悬停、拖动时铺浅的选中色，不画把手。悬停、按下铺浅的选中色，同下拉框。消息框图标 32（Fusion 是 48）。字体下拉框从 `FontBox::create` 建：弹出列表换成普通下拉框的条目画法，不画 Qt 自带的彩色「TT」字体图标（它在 `QFontComboBox` 自己的构造里装上，样式的 `polish` 赶不上）。
  - 标准图标（`QStyle::standardIcon`）换成同风格的单色细线图（`src/line_icon_engine.h` 的 `LineIconEngine`，按要的大小直接画、不缩放图片）：消息框的警告（三角叹号）、信息（圆里 i）、提问（圆里问号）、错误（圆里叉），日历翻页的左右折角，搜索框清除和停靠窗关闭的细线叉，停靠窗浮动的两个错开方框，工具栏放不下时的双折角。墨色 `#303030`，禁用取禁用字色。其余标准图标照旧取 Fusion 的（界面上用不到）。
- `StatusTone` / `StatusColors`：正常、告警、超下限、检修、通讯中断，纸面和深色各一组。告警类只在未复归时着色，已恢复时退回正常（`apply` 恢复继承的调色板）。
- `SymbolColors`：画面图元的墨色（深底、浅底两套）、合位红、分位绿、不定品红，以及按电压等级的配色（取值和出处见 `docs/ui/sld-style.md` 第 3 节）。合、分、不定是遥信位置色，不走 `StatusTone`。仪表类图元的面板色和边框色（`panel`、`bezel`）、曲线图面和网格（`chartFace`、`chartGrid`）、数码管的黑底和亮段（`ledFace`、`ledOn`；只画亮段）、压板接线柱的铜色（`brass`）也在这里，取值见 `src/symbol_colors.cpp`。
- `Metrics`：字体族（微软雅黑优先）、正文字号 10pt、间距 4、行高 = 字高 + 6。全程序只在这里定义字号。`prepareHighDpi()` 在建 `QApplication` 前调用：开高 DPI 缩放、高 DPI 图标，缩放比不取整（Qt 5.14 起的 `PassThrough`），并去掉对话框标题栏上没用的「?」（`AA_DisableWindowContextHelpButton`）。应用字体和画面、报表里另起的字体（`applyTextRendering`）都用灰度抗锯齿（`NoSubpixelAntialias`）、全对齐（`PreferFullHinting`，Windows 上因此用 GDI 画字）：ClearType 的彩色子像素在 150% 这类非整数缩放下字边发蓝发橙（用户 2026-11-25「文字撕裂」「毛边过重」、2026-11-27「字体毛边」）；Qt 5.15 的 DirectWrite（只竖直对齐或不对齐时用它）不认 `NoSubpixelAntialias`，实测黑底白字照样一半亮像素带彩。
- `LayoutAudit`：版面检查。只看已显示的控件，按各自字体量：标签、按钮、复选框的宽高放不下文字；下拉框编辑区放不下选项；日期、数值框和只读输入框放不下内容；页签、表头文字被截短；表格行高小于字高，看得见的格子被截成「…」（悬停能看全文的不算）；工具条溢出；顶层窗口超出屏幕。`arp_ui_add_layout_tests(prefix target)`（本目录 CMakeLists 定义）注册 `<prefix>_layout_1k100` 到 `_2k150` 六个 ctest。
- `Icons` / `IconKind`：界面图标，PNG 图片 `icons/<边长>/<名字>.png`（见下文「图标」），`Icons::sides()` 是提供的边长，`Icons::resource(kind, 边长)` 是某张图的资源路径。种类：文件与编辑（新建、打开、保存、撤销、重做、剪切、复制、粘贴、删除、检查），排列（六种对齐、两种等距、旋转、两种翻转），视图（放大、缩小、适合窗口、1:1、网格、吸附、标尺、预览），点表（表格、新增行、复制行、删除行、记录详情、导出、导入、刷新），告警框（确定所有、暂停、打印、历史查询、设置、隐藏、排序），运行入口（开始/应用、主接线图、告警、监视、组态工具、用户、电源），静音，导航树的分组（文件夹）和页（文档）。`Icons::attach(action, kind)` 配图标并把悬停提示设成「去掉助记符和省略号的文字 + 快捷键」，动作已有自定提示时保留；文字运行中会变的动作（撤销、重做）只用 `Icons::icon(kind)`。
- `Icons::appIcon(AppIcon)`：产品程序的启动图标，共 13 种：有界面的 5 种（`Client`、`Studio`、`Launcher`、`DbConfig`、`Maint`）和后台程序的 8 种（`RealtimeDb`、`Front`、`Scada`、`Calc`、`History`、`Standby`、`Sound`、`Archive`）。主程序用 `QApplication::setWindowIcon` 设成窗口和任务栏图标；图片是 `icons/apps/<边长>/<名字>.png`，边长见 `Icons::appSides()`。
- `ToolBar`：统一的工具条（见上表）。需要图标旁带字的（告警框按 NS3000 的样子）用 `setToolButtonStyle` 改。
- `TextRole` / `TextRoles`：分节标题加粗，说明和只读地址类字段用弱化色（调色板的占位字色）。
- `Role` / `Session`：匿名、监视、值班员、维护四个角色，`Session::allows(required)` 判断页面是否可见或可创建。
- `UserDirectory`：用户目录接口，只定义接口。内存样例实现在 `arp_client`，接入配置库后换成数据库实现。
- `PageSpec` / `PageRegistry`：挂页接口。页面 id 用点分小写，如 `sld.main`。
- `TreeFilter::apply(tree, needle)`：选择窗的树按搜索框筛选，只看叶子的文字（不分大小写），找到的叶子连同上层留着，搜索字非空时全部展开。
- `csv_text.h`：导出表格的 CSV 字段、行和拆行（含逗号、引号、回车、换行的字段加引号，引号写两遍）。
- 下拉框弹出成有行数上限的下拉列表（`Style` 的 `SH_ComboBox_Popup` 为假）：Fusion 原来的菜单式弹出把所有条目一次摆开，几百个字体名铺满整屏。
- `DataTable`、`CommandButton`（主操作 / 次要 / 撤销）、`StatusLabel`、`WrapLabel`、`Panel`、`Notice`（提示、警告、确定 / 取消确认；删除、导入、切换库这类操作用 `confirmAction`，按钮写动作、缺省取消）：公共控件。`DataTable::fitColumns(view, minChars, maxChars)` 让表格列宽按内容展开，多余的宽度留空，不把最后一列拉满（用户 2026-11-17 要求「列宽应该按需展开，多余部分允许空白」）。
- `LoginDialog`、`SessionPublisher` / `SessionSubscriber`：共享登录窗和运行程序到组态工具的登录共享通道。
- `QtTranslation`：Qt 自带对话框（选颜色、选文件、「确定」「取消」、输入框的右键菜单）的中文译文，`install(app)` / `remove(app)`，见下节。

## Qt 自带文字的中文

程序自己的文字是 `tr()` 中文源串，不依赖译文。Qt 库自己的英文要装 Qt 的译文 `qtbase_zh_CN.qm`，由 `arp::ui::QtTranslation::install(app)` 装上，`remove(app)` 卸下：

- 依次找可执行文件旁的 `translations` 目录（安装目录里放的 `qtbase_zh_CN.qm`；Windows 上 windeployqt 写的 `qt_zh_CN.qm` 也认），再找 Qt 自己的译文目录（从构建目录运行时）。都找不到时对话框留英文，程序照常运行。
- 运行监视（`arp_client`）、系统维护（`arp_maint`）、数据库配置（`arp_dbcfg`）和通讯配置的独立程序在建好 `QApplication` 之后装上。组态工具跟随它的语言设置：选中文时装上，选英文时卸下（`qt/src/studio/src/studio_i18n.cpp`）。
- Linux 上这份译文在 Debian / Ubuntu 的 `qttranslations5-l10n` 包里，安装目录要它才有中文对话框（`qt/cmake/products.cmake` 找不到时给一条提示）。
- 自检：`arp_ui_qt_translation_check`（ctest `ui_qt_translation`），在装了该包的机器上核对真的译文。

## 图标

图标都是 PNG 图片（32 位带透明通道），放在 `icons/`，由 `icons/arp_ui_icons.qrc` 编进库里。换图标只要用同名同尺寸的 PNG 覆盖；新加一种图标要同时改 `IconKind`、`icons.cpp` 的文件表和 qrc，每个边长各放一张。

**界面图标**（`icons/<边长>/<名字>.png`）：边长 16、24、32、36、48 各一张。菜单和表格里按 16 像素显示、工具条按 24 像素显示，开了系统缩放后 Qt 按「逻辑尺寸 × 缩放比」取图，所以 100%、150%、200% 下都有原尺寸的图（16→16/24/32，24→24/36/48），125% 之类取大一档的图缩小。禁用态不另出图，由 Qt 按样式自动变灰。

2026-11-14 按用户要求（「图标过于花哨」）改成**朴素统一的单色线框**：

- 原稿是代码：`tests/icon_painter.cpp`，在 24 格网格上画，活动区 3～21 格；线宽 24 像素时 1.5 像素，按边长等比，小图不细于 1.25 像素；圆头圆角；不填色（打印机的出纸点这类小圆点除外）。
- 只用一种墨色 `#303030`（`kIconInk`），浅色纸面上清楚。**颜色只表示状态**：图标本身不带颜色；告警、运行、通讯中断这些状态由状态色的控件（告警灯、状态提示）表示，不画进图标。
- 画法：文件、编辑用常见的通用图形（页、文件夹、磁盘、剪刀、剪贴板、垃圾桶）；对齐和等距画一条参照线加两块；箭头是线加折线箭头；新增、删除、复制行用表格旁边的加号、减号、两个方块；主接线图仍用电力系统的图形语言（母线、开关、出线），单色。
- `folder`、`document` 原给导航树的节点用，导航树按 NS3000 的样子不画节点图标后暂时没有用处；任务栏的静音开关用 `mute`。
- 换图标、加图标：改 `tests/icon_painter.cpp`（新种类还要改 `IconKind`、`icons.cpp` 的文件表和 qrc），再在构建目录运行 `arp_ui_icon_check --generate-png <仓库>/qt/src/ui/icons` 重画全部 PNG 并提交。`ui_icons` 核对提交的 PNG 与原稿逐像素一致、只用一种墨色。

**启动图标**（`icons/apps/<边长>/<名字>.png`）：边长 16、24、32、48、64、128、256 各一张。原稿是代码 `tests/app_icon_painter.cpp`，在 48 格网格上画：圆角底块带从上到下的渐变和一圈细边，四角透明，16 像素也认得出。13 个程序画成一个系列，分两类：

- **有界面的程序**：各自的亮色底块、白色图形。`client`（运行监视，底 #1F3A5F）是母线上一台合位的红色开关和一台分位的绿色开关；`studio`（组态工具，底 #1E5BB8）是画图的网格点、一段接线和一支铅笔；`launcher`（启动与守护，底 #15803D）是电源键；`dbcfg`（数据库配置，底 #475569）是圆柱加齿轮；`maint`（系统维护，底 #6B3FA0）是圆柱加扳手。
- **后台程序**：共用一块石墨色底块（#242E3D），图形各用一种颜色。`rtdb`（实时库）是三层叠放的内存，`front`（前置通讯）是来回两支箭头，`scada`（监控处理）是一段脉冲波形，`calc`（实时计算）是求和号，`history`（历史存储）是表盘加回转的箭头，`standby`（主备）是上下两台机器和中间的同步箭头，`sound`（告警声音）是喇叭和两道声波，`archive`（备份恢复）是箱子和放进去的箭头。

换图标：改 `tests/app_icon_painter.cpp`，在构建目录运行 `arp_ui_icon_check --generate-app-png <仓库>/qt/src/ui/icons/apps` 重画 PNG 并提交。


换了启动图标的 PNG 后在仓库根运行 `qt\tools\run-msvc.bat qt\build-msvc\src\ui\arp_ui_icon_check.exe --export-ico qt/src/ui/icons/apps` 重新生成 `.ico`（七种边长的 PNG 原样放进去，可执行文件的图标取它）并一起提交；`ui_icons` 会核对两者一致。看效果用 `arp_ui_icon_check --export-png <文件>`（Windows 上设 `QT_QPA_PLATFORM=windows`，离屏平台没有字库写不出文件名）。

## 登录角色

`Role` 的取值待配置库确认。以下是已在导出中核对过的列，映射未定：

- `CFGSYSUSER`：`PERSONID`、`PERSONNAME`、`USERGROUPID`、`USERAUTHORITY`、`PASSWORD`、`USERROLEID`、`ALLOWOPER`、`ALLOWMON`。
- `CFGSYSUSERGROUP`：`ID`、`USERGROUPNAME`、`USERGROUPAUTHORITY`、`USERROLEID`、`ALLOWOPER`、`ALLOWMON`。
- `STDUSERGROUPAUTHORITY`：`USERGROUPID`、`USERGROUPNAME`、`GROUPAUTHORITY`。

接入时：用户的角色由 `USERAUTHORITY` 或 `USERROLEID` 经用户组映射得到，`ALLOWOPER` / `ALLOWMON` 决定能否操作、能否监视。具体取值等 L3 的配置库确认后再定。

## 源码

- `include/arp/ui/`：对外头文件。
- `src/`：实现。
- `icons/<边长>/`：界面图标的 PNG；`icons/apps/<边长>/`：启动图标的 PNG；`icons/apps/*.ico`：由 PNG 生成的 `.ico`；`icons/arp_ui_icons.qrc`：资源清单。
- `tests/`：自检。
