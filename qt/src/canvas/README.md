# arp_canvas（画面与组态）

主接线图的画面模型、绘制、编辑和运行态显示。运行态由刷新器按绑定表从实时库取数，经决策器得到每个图元的显示状态（`sld_refresher`、`sld_decision`、`sld_binding`）。

## 对应的表

- `PICFILEINFO`、`SCENEFILEINFO`、`PICENGINEERINFO`：画面内容与文件信息（`CanvasDocument`）。
- `RTANALOG`：遥测点，限值列 `ALARMTOP`、`ALARMBOTTOM`，告警允许 `ALARMAVAILBLE`（运行目录，`loadRuntimeCatalog`）。
- `RTDIGITAL`：遥信点，点类型 `POINTTYPE`，合位点 `CLOSEPOINTID`、分位点 `OPENPOINTID`（运行目录）；描述 `YXSIGNALNAME`、厂站 `SITEID`、间隔 `BAYID`、关联遥控 `LINKCTRLID`（悬停信息卡）。
- 悬停信息卡另读（`loadRuntimeCatalog`）：`RTCONTROL.CTRLSIGNALNAME`、`RTPOWER.YMSIGNALNAME`、`ARPSET.YSSIGNALNAME`（描述），`RTANALOG.SIGUNITNAMEID` → `STDVALUNIT.VALUNITNAME`（单位），`CFGSITE.SITENAME`、`CFGBAY.BAYNAME`/`SITEID`、`CFGEQUIP.EQUIPNAME`/`BAYID`。`ARPSET`、`STDVALUNIT` 不在配置快照里，直接读表，读不到时卡上只少这几个名称。
- `SYMBOLGRPPOLICYINFO`：策略 `REMARK`，版本 1 与版本 2 的编解码见 `decision_policy_codec`。当前未从配置库装入，待 L3 装载。
- `SIGNDATA`：挂牌标志。当前未装入，待 L3 装载。
- `CFGEQUIP.VOLTID` → `STDVOLTAGETYPE.VOLTAGEID`、`VOLTAGENAME`：图元电压等级自动识别用的设备电压（`voltage_inference`）。组态工具从缓存取 `CFGEQUIP`，`STDVOLTAGETYPE` 不在缓存里，接库时直接读（`StorePointCatalog::equipVoltages`）。

## 待确认

- `kDoublePointType = 2`（`sld_decision.h`）：`RTDIGITAL.POINTTYPE` 中表示双点遥信的取值。待用户确认，确认前只在这一处定义。
- 双点的两位来自 `CLOSEPOINTID`（合位）与 `OPENPOINTID`（分位），10 为合、01 为分、00 与 11 为不定。
- 线索（组态工具「信号属性」的选项）：单点、合成双点、实双点、整型遥信，对应 `POINTTYPE`。双点有「合成双点」和「实双点」两种，两种的数值约定未确认，`kDoublePointType = 2` 只是暂定。
- `RTDIGITAL.ALARMSIGNALTYPE` 的取值（待现场确认，暂定 0 事故、1 预告、2 告知，集中在告警流的一处常量）。空值不进事故、预告、告知三个页签，只进 COS。

## 目标清单

- `arp_canvas`：静态库。
- `arp_canvas_runtime_check`（ctest `canvas_runtime`）：品质位判可信度（无效位 0x80 为品质无效、非当前值 0x40 按过期、溢出和测试位不算通讯中断，位定义同 scada 的 `quality.h`）、决策真值表、REMARK 往返、刷新器与子进程 `arp_rtdbmng`；运行画面的名称标注（自动摆放、按偏移摆放、跟着图元走、隐藏和避雷器不画、遥测值在名称下方、点名称等于点图元）；悬停信息卡的内容（设备名、厂站间隔、双点开关的合位分位、关联遥控、隐藏关联、遥测单位、遥控图元、没关联不弹、品质无效与断链）；通讯中断的白底块只铺图形本体、块外引线不变暗；编辑画面的悬停提示。
- `arp_canvas_station_check`（ctest `canvas_station`）：临时 SQLite 库装入合成夹具，样例站绑定，子进程 `arp_rtdbmng` 写值，核对刷新结果；断面上点的品质置无效位（前置通讯中断时的做法，值保持）后开关画通讯中断、遥测显示 `***`、中断点数跟着变，清掉后恢复；运行目录里信息卡用的厂站、间隔、单位、遥设描述。
- `arp_canvas_editor_check`（ctest `canvas_editor`）：编辑命令层。每个命令执行、撤销、重做后逐项回到期望状态；剪贴板跨画面粘贴带过绑点；绑点类型检查；四类关联问题逐项检出；QTCONTENT 往返（含第 12 版的名称标注，旧版读进来是自动摆放）。
- `arp_canvas_palette_check`（ctest `canvas_palette`）：图元库预览的颜色。预览黑底；一次设备按所选电压等级着色（缺省 35kV，换 110kV 全部一次设备变色，「不着色」时没有彩色），没有端子的图元不随等级变；母线预览保留厚度；拖出的数据带电压等级。颜色按色调比。`--snap <目录>` 另存预览总表和面板截图。
- `arp_canvas_widgets_check`（ctest `canvas_widgets`）：图形组态的公共小部件（`studio/src/color_button.h`、`style_fields.h`）。颜色按钮写色样和颜色值，有空值时下拉「选择颜色… / 空值」、选空值发一次信号；线型四项，点划线读进来写回去不变；文字样式四行（字体、字号、字形、颜色）行名带冒号，字号能缺省时 0 写「缺省」，名称标注没有下划线；模板预览按设备像素比画。
- `arp_canvas_voltage_check`（ctest `canvas_voltage`）：图元电压等级自动识别。电压名称解析；沿连线、端子重合、端子落在母线上传播，遇变压器为止，主变上端取高压、下端取低压，低压侧没有来源时不取高压侧的；没接线的按在主变上方、下方；主变低压侧手填；手工优先、一个手工改错的开关不把整段带偏；冲突（多数与少数、一样多、手工与库里不同）；修改后识别与撤销同在一条记录；第 13 版标志往返、第 12 版推出。组态工具部分用临时 SQLite 库：设备电压从库里取，母线关联设备、连线后识别，属性窗缺省「自动（按接线）：110kV」、选 10kV 为手工并显示冲突，冲突写进信息输出带定位，库里改了设备电压后打开的画面重新识别。
- `arp_canvas_repaint_check`（ctest `canvas_repaint_100`、`_125`、`_150`、`_175`，按系统缩放各跑一遍）：编辑画布残影。在画面编辑场景上拖动图元、名称标注和基本图形、框选、控制点拉伸、母线拉长、连线、方向键移动、滚动，每步取后备缓冲里局部重画的像素，与整幅重画逐像素比较；另打出 2000 图元画面上拖动一步的耗时（局部重画与整幅重画对照）。`--snap <目录>` 有残影时另存图。
- `arp_canvas_studio`：静态库，组态工具的「图形组态」分区（`studio/`）：导航四个页签和画面编辑页 `PicturePage`。只由 `arp_studio` 链接，`arp_client` 不带它。画面经 `arp::db::Database` 绑定参数读写 `PICFILEINFO.QTCONTENT`、`SCENEFILEINFO`，`PICCONTENT`（NS3000 原格式）不改写。

## QTCONTENT 格式

当前版本 13，1 到 12 版照读。版本 13 在每个元素末尾加电压等级是自动还是手工（`voltageAuto`、`lowVoltageAuto`），之前的版本读进来电压为 0 的按自动、非 0 的按手工。版本 12 在每个元素末尾加名称标注（`NameLabel`：是否挪过、相对图元原点的偏移、隐藏、字体、字号、粗斜体、颜色），之前的版本读进来是自动摆放。版本 11 在每个元素末尾加数值量的前缀、后缀、显示「+」「-」、显示数值和文字颜色（`ShapeStyle`），透明度（`opacity`），隐藏关联（`hideLink`，遥信为 1 时运行画面不显示该图元），以及组态工具属性窗里改过的显示策略（`ElementDecisionConfig::remark`，第 2 版 REMARK 编码，保存画面时写回 `SYMBOLGRPPOLICYINFO`）。版本 10 在每个元素末尾加基本图形的顶点（`points`）和样式（`ShapeStyle`：线色、线宽、线型、填充、字体、字号、粗斜下划线、文字对齐、遥测显示格式、按钮跳转画面、图片文件、圆弧角度），在画面末尾加画面属性（`CanvasPictureProps`：宽高、背景色、网格间距、网格显示、吸附）。`kind` 以 `@shape:` 开头的元素是基本图形（直线、折线、矩形、圆角矩形、椭圆、圆弧、多边形、文字、图片、按钮、遥测数值框），由编辑器画，不走图符库。

数值量的显示格式（`analog_text.h`）：`d+.dd` 整数位不限、两位小数；`ddd.d` 整数位至少三位补 0；`##.##`（旧写法）同 `d`。运行时遥测文字按图元上的格式、前后缀和符号拼（`TelemetryReading::textFormat`）。

安全标示牌角标（`sign_badge_item`，docs/ui/sld-runtime.md 第 8.3 节）：`signBadgesOf` 把一个设备的在挂牌（`ElementSignInfo`，运行程序按 `HISSIGNDATA`、`CFGSIGNMODEL` 填）按短字合成角标，`WiringScene::setElementSigns` 在图形本体右上角外侧画一摞小牌（闭锁类红底白字、提示类黄底黑字），图形按挂牌画黄底块；`WiringScene::clearDisplayState` 让模拟预演结束后原来没有实时状态的图元回到静态外观。

悬停信息卡的内容（`element_info`，docs/ui/sld-runtime.md 第 6 节）：`describeElement` 按画面、运行目录和刷新器最近一次读数（`SldRefresher::lastDigital`、`lastAnalog`）拼出设备名、厂站、间隔、开关位置、挂牌和每个关联信号的描述、值、品质、时标；未确认告警由运行程序填。编辑画面的悬停提示只写图元名和信号描述，运行画面不给提示。

名称标注（`name_label_item`，docs/ui/sld-style.md 第 6 节）：图元的设备名、设备编号是单独的场景项 `NameLabelItem`，不是图元的子项（图元旋转、缩放时字不转）。图元移动、变形、显隐、透明度、层次变化时由 `NodeGraphicsItem::itemChange` 通知它跟着走；编辑画面上单独拖动名称时把偏移写回画面数据（`WiringScene::syncNameLabel`），图元也选中的一起拖时偏移不变。运行画面上遥测值写在名称下方一行，点名称等于点图元。组态工具里双击名称弹出文字属性窗（`studio/src/label_dialog`）。光字牌（4001）的名称是关联遥信的描述，没单独拖开时写在牌面里（`annunciatorTextRect`，牌面取 symbols 的 `SymbolRenderer::annunciatorFace`）：折行居中，放不下时缩字号到最小 9 像素（`fitAnnunciatorFont`，按粗体也放得下来定），再放不下末尾省略（`elideAnnunciatorText`），牌子缩放后重新量（用户 2026-11-23）。关联遥信时名称跟着写成描述的图元由 `scene_association.h` 的 `takesSignalDescription` 定（光字牌、信号灯、软硬压板、投入退出），拖放、属性窗选点、信号关联面板都用它。

`WiringScene::setDarkCanvas(true)` 让编辑态也用黑底：图元、名称、端子和连线按深色底取色（组态工具的画面编辑器用它）。

重画：编辑视图用局部重画（`MinimalViewportUpdate`），大画面上拖动只重画变了的几块。系统缩放是小数时重画区的边落在设备像素中间，`WiringScene::drawBackground` 铺底不开抗锯齿并向外多铺一圈（由裁剪限住），边上像素整个盖住，不透出视口的纸面白底和图元原来的颜色；框选框由 `EditorView` 在框变化时连旧框一起向外扩两像素补画。

## 编辑命令层

- `scene_edit`：不带撤销的纯修改函数，作用于 `CanvasSceneData`。包括移动、旋转 90 度、翻转、缩放、母线拉长、样式、对齐（6 种）、等距分布、等宽等高、层次（4 种）、组合、锁定、删除、图层、剪贴板、查找。尺寸语义：`(x, y)` 为未旋转外框左上角，宽取 `width`、其次母线 `length`、最后缺省 40。
- `scene_editor`：`SceneEditor` 持有 `QUndoStack`，每次修改入一条 `SceneEditCommand`。命令保存修改前后的整份画面（数据隐式共享，入栈开销小），撤销和重做整体替换。没有改动时不入栈。
- `scene_association`：绑点的类型检查（`bindingAllowed`）、绑点与决策信号的写入（`applyPointBinding`、`applyDecisionSignal`，由 `SceneEditor::bindPoint`、`setDecisionSignal` 调用）、关联检查（`checkAssociations`）。点表索引 `PointIndex` 由调用方装入，检查时不访问数据库。
- 关联检查只报四类：未关联、点不存在、同一点被多个开关关联、遥控与同装置遥信不在同一间隔（同一装置号下，间隔号不同即为问题，记在遥控图元上）。组态工具另把电压等级冲突（`AssociationProblem::VoltageConflict`，由 `inferVoltages` 给出）并进同一份结果。
- `voltage_inference`：图元电压等级自动识别（`inferVoltages`、`applyInferredVoltages`、`parseVoltageName`），规则见 docs/ui/studio-frame.md 4.2「电压等级」。设备电压 `EquipVoltageMap` 由调用方装入，识别时不访问数据库。`SceneEditor::setAfterEdit` 让组态工具每次修改后重新识别，结果与修改同在一条撤销记录里；运行画面不识别，只按保存的电压着色。
- 未完成：线宽、线色、线型、填充色、字体等样式字段，以及图元的显示变换（旋转、翻转、缩放的绘制）由画布视图实现，依赖 L6 的外观规范；`WiringScene` 仍用自己的 `nextElementId()`，接入编辑器时要改用 `freshElementId()`，否则两边的 id 会冲突。
- QTCONTENT 格式版本 9：图元增加 `width`、`height`、`rotation`、`flipX`、`flipY`、`groupId`、`locked`，版本 8 及以下仍可读。
- QTCONTENT 格式版本 16：曲线元件的图表配置 `ChartElementConfig::style`（`chart_style.h` 的 `ChartStyle`：标题、曲线类型、图例位置、四种颜色、五个显示开关、横轴纵轴的最小值最大值刻度、各条曲线的名称颜色样式值类型刷新周期纵轴比例和关联遥测 `RTANALOG.YCSIGNALID`），不对应数据库列；没配过的按种类取缺省（`chartStyleOf`），图元库拖出来只有 GRAID 的也认得（`chartKindOf`）。
- QTCONTENT 格式版本 17：控件（按钮）的动态数据连接 `ShapeStyle::linkType`、`systemFunction`（`control_action.h`：不连接、画面跳转、系统量；系统量八项），不对应数据库列；之前只设了 `targetPicId` 的按钮按画面跳转。
- QTCONTENT 格式版本 18：变压器各侧绕组的接线方式 `CanvasElement::windingHigh`、`windingMiddle`、`windingLow`（`symbols::WindingConnection`），不对应数据库列。`scene_association` 的 `isPassiveEquipment`：变压器、母线、互感器、避雷器、电容器、电抗器、馈线、地线不关联数据点（`bindingAllowed` 拒绝并说明），颜色按接线识别的电压等级。
- QTCONTENT 格式版本 19：A/B 双网元件的 `CanvasElement::netAYxId`、`netBYxId`（RTDIGITAL.YXSIGNALID）和型号 `netModel`，不对应库列。运行时编成 `RuntimeKind::DualNet`（A网放 `closedPointId`、B网放 `openPointId`），`DisplayState::netA`、`netB` 给出两路状态（docs/ui/sld-runtime.md 5.2）。
- QTCONTENT 格式版本 20：新能源动态元件的辅助遥测 `CanvasElement::auxYcId`（RTANALOG.YCSIGNALID）和量程 `fullScale`，不对应库列。运行时编成 `RuntimeKind::Gauge`（`analogPointId`、`auxPointId`、两路单位），`DisplayState` 的 `hasValue`、`value`、`text` 和 `hasAux`、`auxValue`、`auxText` 给出两路值；风机出力的叶片、储能的充放电箭头、光伏板的光带、潮流方向箭杆里的人字由 `WiringScene` 的 100 ms 定时器按时间推，速度按功率由 `SymbolRenderer::gaugeAnimationRate` 定（docs/ui/sld-runtime.md 5.3）。
- QTCONTENT 格式版本 22：信号表格元件（GRAID 6004 遥测表格、6005 遥信表格，用户 2026-11-23）的配置 `CanvasElement::table`（`table_style.h` 的 `TableStyle`：表格类型、行数、各列的显示内容 / 表头文字 / 宽度比例、各行关联的信号号 / 描述 / 单位、表头颜色、字号），不对应数据库列；每个元素末尾一个「有没有表格」标志，第 21 版及以前的画面照读，没配过的按 GRAID 取缺省（`tableStyleOf`：遥测三列信号点描述 / 实时值 / 单位，遥信两列信号点描述 / 信号灯，8 行）。表格类型跟着 GRAID。信号拖到表格上由 `appendTableSignal` 排到下一个空行：遥测表格只接遥测、遥信表格只接遥信，已在表里的不重复排，行排满了拒绝（不自动加行，组态工具在状态栏说明，行数在属性窗「表格配置」里改；改行数不改高度时高度按原行高跟着变）。运行时编成 `RuntimeKind::Table`，每行的值放在 `DisplayState::rowTexts`、`rowLamps`（docs/ui/sld-runtime.md 5.4）。拖入时描述取 `StorePointCatalog::signalName`、单位取 `analogUnit`（RTANALOG.SIGUNITNAMEID → STDVALUNIT.VALUNITNAME，量纲表在组态工具的缓存里）；描述或单位留空的行由 `fillTableBlanks` 按点表补上显示，`WiringScene::setPointNames`、`setAnalogUnits` 给点表（运行程序取运行目录，组态工具取 `StorePointCatalog::runtimeCatalog`），画面内容不改（用户 2026-11-23）。
- `table_painter`：信号表格按图元宽高画（`paintSignalTable`），编辑时画示意值（`sampleTableValues`）；`table_config_panel`（组态工具一侧）是属性窗的「表格配置」页（docs/ui/sld-style.md 第 12 节）。
- `template_repository`（组态工具一侧）：模板图元的存取。画面上选中的图元去掉现场关联、挪到原点后存成一段画面内容，写进 SYMBOLFILEINFO（GRPID 7，GRAID 90001 起）和 FILECONF（FILETYPE 7，FILECONTENT），新建、改名、删除经在线修改记版本；没接库时放内存。`template_palette` 是导航「模板」页签，`PicturePage::insertTemplate` 用 `pasteClip` 换新号后编成一组放下（docs/ui/studio-frame.md 4.2「模板」）。
- `element_geometry`：图元的摆放几何（`elementOrientation`、`elementTransform`、`symbolBodyRect`、`elementTerminals`）。编辑画面、运行画面摆图元和按数据算端子位置（电压识别、线条吸附）共用这一份，原先三处各写一份。
- `unit_text`：画在运行画面、表格、悬停卡上的单位，℃、℉ 换成 °C、°F（有的 Linux 字体没有 ℃ 的字形，画成空白）。运行目录装单位、表格画单位列、遥测文本框画前后缀都走这里。
- `measure_color`：量测的相别（`measurePhaseOf`）和字色（`measureTextColor`：A 黄、B 绿、C 红，其他白，色值在 `SymbolColors`）。样例主接线图和组态拖遥测到遥测文本框上共用这一份（docs/ui/sld-style.md 第 7 节）。
- `line_attach`：直线、折线的端点吸附在图元端子上（`CanvasElement` 的 `startElementId`、`startPort`、`endElementId`、`endPort`，画面内容第 21 版）。`followLineAttachments` 在每次修改后把吸附的端点挪回端子上（组态工具接在 `SceneEditor::setAfterEdit`），拖动图元时编辑场景就地跟上；复制粘贴、按间隔复制时吸附换成新图元的号，没一起复制的去掉吸附。运行画面照存下的顶点画。
- `shape_item`：基本图形的画法 `ShapeItem`（原在组态工具的编辑场景里），编辑画面和运行画面共用；运行画面（`WiringScene` 运行外观）用它画文字、控件等，数值框仍是图元（docs/ui/sld-runtime.md 8.2）。
- `chart_painter`：曲线元件按图元宽高画整张图（`paintChart`），编辑时画示意数据（`sampleChartSeries`）。运行时 `compileBindings` 把曲线元件编成 `RuntimeKind::Chart`，`SldRefresher` 给实时曲线取样，经 `chartSampled` 交给 `WiringScene::applyChartSeries`；历史曲线与统计图由 `chart_history_loader`（`sceneHasHistoryCharts`、`loadChartHistoryElement`、`loadChartHistoryScene`）经 `arp_hisstore_query` 从 `HTDAYSTORE` / `HTDAYSTORE_DATA` 取数（docs/ui/sld-runtime.md 5.1）。

## 合成夹具

- `tests/station_fixture.sql`：测试光伏电站的合成数据（遥信 1 至 30，遥测 1 至 49），不对应任何现场站。加载前先执行 `db/ghlxagc-scada/sqlite/01_schema.sql`。
