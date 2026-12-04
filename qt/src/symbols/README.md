# arp_symbols（图符库）

图元种类与目录、矢量绘制、端子、画布显示策略。种类定义只在本库一处，画布和 draw 都从这里取。

## 对应的表

- `SYMBOLFILEINFO`：GRAID（种类）、GRATYPE（图形类型码）、GRPID、GRANAME、REMARK、FILEID。
- `SYMBOLGRPINFO`、`SYMBOLGRPPOLICYINFO`：符号组与画布显示策略。
- `STDEQUIPTYPE`：一次与新能源种类对应的设备类型行（EQUIPTYPEID 与 GRATYPE 取同值）。

导出里这些表没有数据行，编号以 `include/arp/symbols/symbol_kind.h` 为准，与 draw 样例、画布调色板的写库取值一致。

## 编号约定

- 种类 `SymbolKind` 的取值就是 `SYMBOLFILEINFO.GRAID`。形状图元的 GRATYPE 与之同值：断路器 1、隔离开关 2、……、有载调压 54。
- 新能源沿用 draw 的 13 到 18，汇流箱沿用目录已有的 26；储能变流器 PCS 19（2026-11-29）。
- 厂站高频补充的一次设备（2026-11-29，GRPID 1）：熔断器 32、负荷开关 33（三态，同开关绑）、双分裂变压器 34（三端子，`windingCount` 3）、自耦变压器 35（`windingCount` 2）、消弧线圈 36、接地电阻 37、电动机 38、负荷 39、阻波器 40、SVC 41、充电机 42、蓄电池组 43、柴油发电机 44；负荷开关（横向）105。画法见 docs/ui/sld-style.md 12.1，在 `symbol_shapes_station.cpp`。
- 横向的断路器、隔离开关、接地刀闸 GRAID 101、102、103（2026-11-17）：GRATYPE 与设备类型取竖向那个（1、2、3），`SymbolKindInfo::baseKind` / `SymbolKindTable::baseKind` 给出；画法是竖向图形逆时针转 90°，端子在左右两端；不另列设备类型（`builtinStdEquipTypes` 不含）。按种类认开关、手车的地方都用 `baseKind`。
- 新能源动态元件 GRAID 2001 到 2005（储能SOC、光伏出力、风机出力、风向、日照，GRPID 2，GRATYPE 0，不是设备，没有端子；`SymbolRenderer::isGauge`，按 `SymbolLook` 的 `gauge*`、`text`、`subText`、`animAngle` 画，`gaugeSample` 给图元库和编辑画面的示意值），2026-11-19 新加。
- 曲线统计 GRAID 3001 到 3003，GRATYPE 301 到 303。二次 4001 到 4004，运行状态 5001 到 5008，四遥显示 6001 到 6009，GRATYPE 为 0（6006 潮流方向、6007 圆形表盘、6008 模拟量棒图、6009 主变档位是 2026-11-29 新加的动态监视元件，同新能源动态元件走 `isGauge` 和 `gaugeSample`，在 `symbol_shapes_monitor.cpp`）（6004 遥测表格、6005 遥信表格是 2026-11-23 新加的，图元库里只画带表头的小表，放到画面上的完整表格由 canvas 的 `table_painter.h` 画）。5003 五防、5004 投入退出、5005 时间是 2026-11-17 新加的；5006 双网装置、5007 双网交换机、5008 双网计算机（`SymbolRenderer::isDualNet`，面板里写 `SymbolLook::text` 名称、`subText` 型号，两个网口按 `netStates`）也是。

## 目标清单

- `arp_symbols`：静态库，公开头文件在 `include/arp/symbols/`。
- `arp_symbols_gallery_check`（ctest `symbols_gallery`）：遍历全部种类与状态，断言图形非空、合红分绿、端子在包围盒内，通讯中断、检修的底块贴身、块外引线是电压色；检查样例主接线图的端口号与图元不重叠。
  `--snap <目录>` 另外输出 `symbols_gallery.png`（白底）、`symbols_gallery_dark.png`（黑底）与 `main_wiring.png`。截图用 `QT_QPA_PLATFORM=windows`。

## 公开接口

- `SymbolKindTable`：种类表。`info(kind)` 返回名称、GRATYPE、GRPID、默认尺寸、状态数、端子表；`editState(kind)` 是编辑画面和图元库里画用的状态（有分合位置的按分位）；`windingCount(kind)` 是变压器的绕组数。
- `SymbolLook::windings`：变压器各侧绕组的接线方式（`WindingConnection`：无、Y、YN、Δ），画在绕组圆里（docs/ui/sld-style.md 第 3 节前）。
- `SymbolTerminal`：端子的归一化坐标（包围盒内 0 到 1）和向外的轴向单位方向。连线从端子伸出后正交走线。
- `SymbolRenderer`：`paint(painter, kind, state, rect, look)` 画图形；`paintName` 画名称标注，名称与图形分开，由调用方决定是否显示。`annunciatorFace(rect)` 是光字牌凸边框里面的牌面，canvas 把信号描述写在这里面（2026-11-27）。`SymbolLook::interrupted`、`tagged` 时图形本体画在贴身的白、黄底块上，块的范围按种类取本体坐标，引线留在块外照黑底画（2026-11-27）。
- `SymbolState`：常态、分、合、不定、检修、通讯中断。只影响绘制，不入库。不定态只画品红一帧（不定品红，`SymbolColors::indeterminate`），闪烁由调用方的时钟控制。
- `SymbolCatalog`、`SymbolCanvasDisplay`：分组、策略和库行的派生。

## 颜色

图元颜色从 `arp_ui` 取：墨色、合红、分绿、不定品红在 `SymbolColors`；检修与通讯中断取 `StatusColors`。仪表面板和边框、曲线图面和网格、数码管的亮段（只画亮段）、压板的铜色也在 `SymbolColors`。电压等级配色见 `qt/src/ui/README.md`。

## 源码

- `include/arp/symbols/`：对外头文件。
- `src/`：实现。`symbol_kind_info.cpp` 是种类表的唯一定义；`symbol_shapes_other.cpp` 是曲线、二次、压板、五防、投入退出和时间等图形；`symbol_shapes_marks.cpp` 是远方就地、网络状态和四遥显示等标注图（`SymbolRenderer::isCatalogMark`）；`seven_segment.cpp` 是数码管；`symbol_shapes_station.cpp` 是厂站高频补充的一次设备和 PCS，`symbol_shapes_monitor.cpp` 是四遥显示的动态监视元件。
- `tests/`：自检。
