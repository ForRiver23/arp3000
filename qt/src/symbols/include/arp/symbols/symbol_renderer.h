#ifndef ARP_SYMBOLS_SYMBOL_RENDERER_H
#define ARP_SYMBOLS_SYMBOL_RENDERER_H

#include "arp/symbols/export.h"

#include "arp/symbols/symbol_kind.h"

#include <QColor>
#include <QRectF>
#include <QString>

class QFont;
class QPainter;

namespace arp {
namespace symbols {

// 绘制环境。缺省是浅色底（draw 的白纸）；运行画面（主接线图）是黑底，传 onDark。
// 颜色规则见 docs/ui/sld-style.md。
// 变压器绕组的接线方式（用户 2026-11-17「缺失接线方式选择导致无法显示 Y 还是三角接线」）。
// 按整数存在画面内容里（Element::windingHigh 等，格式版本 18）。
enum WindingConnection { WindingNone = 0, WindingY = 1, WindingYn = 2, WindingDelta = 3 };

// 双网元件一路网络的状态：正常绿、中断红、数据无效白，没关联的画暗色（用户 2026-11-17）。
enum NetState { NetUnknown = 0, NetNormal = 1, NetFault = 2, NetInvalid = 3 };

struct SymbolLook
{
    SymbolLook()
        : onDark(false),
          voltageKv(0.0),
          lowVoltageKv(0.0),
          handcart(false),
          tagged(false),
          interrupted(false),
          lineScale(1.0),
          lineStyle(1),
          fontPointSize(0),
          bold(false),
          italic(false),
          overLimit(false)
    {
        windings[0] = WindingNone;
        windings[1] = WindingNone;
        windings[2] = WindingNone;
        netStates[0] = NetNormal;
        netStates[1] = NetNormal;
        gaugeValue = 0.0;
        gaugeAux = 0.0;
        gaugeMax = 0.0;
        gaugeMin = 0.0;
        gaugeHasValue = false;
        gaugeHasAux = false;
        animAngle = 0.0;
    }

    bool onDark;
    // 所在电压等级（千伏）。黑底时图元线条和母线都取该电压色；0 表示不着色，用墨色。
    // 浅色底只给母线着色，其余用墨色，避免黄、青等电压色在白纸上看不清。
    double voltageKv;
    // 跨电压设备（变压器）低压侧的电压等级；0 表示与 voltageKv 相同。
    double lowVoltageKv;
    // 手车开关：断路器上下各画一个开口向外的尖角触头。只对断路器生效。
    bool handcart;
    // 图形颜色：有效时盖过电压色和墨色（显示策略的颜色决策）。开关类不用它，红合绿分不变。
    QColor inkOverride;
    // 挂牌：在图形右上角叠标志牌，不改图形颜色（docs/ui/sld-runtime.md 第 3 节）。
    // 与开关位置同时显示；SymbolState::Maintenance 也画同一块牌，用于没有位置信息的场合。
    bool tagged;
    // 通讯中断，与位置同时显示（用户 2026-11-27「通讯中断反白不应该保留原色彩吗」）：图形本体
    // 画在贴身的白底块上，位置色不变，块外的引线照常（「优化反白区域」）；光字牌盖满图元框，
    // 不铺底块，边框画白。SymbolState::CommBreak 也这样画，用于没有位置信息的场合（按正常画）。
    // 双网、新能源动态元件和自带面板的标注图元不看它。
    bool interrupted;
    // 时间图元显示的文字（运行画面每次重画时给当前时间，格式 yy-MM-dd HH:mm:ss）；空时画当前时间。
    // 双网元件的设备名称也放这里。
    QString text;
    // 双网元件的型号。
    QString subText;
    // 线宽倍数和线型（Qt::PenStyle 的值，1 实线、2 虚线、3 点线、4 点划线），取画面里图元样式的线宽、线型
    // （用户 2026-11-17「线宽线形需要能够配置」）。只用于一次设备和新能源这类线条图元；仪表类图元不变。
    qreal lineScale;
    int lineStyle;
    // 图元里写的字（光字牌、信号灯的信号描述，双网元件的名称和型号，动态元件的读数）的字体、字号、粗体、
    // 斜体，取画面里图元样式的这几项（格式工具栏、右键「文字样式…」改的就是它们）；字体为空用界面字体，
    // fontPointSize 为 0 时按图元大小自动定。
    QString fontFamily;
    int fontPointSize;
    bool bold;
    bool italic;
    // 变压器各侧绕组的接线方式（WindingConnection）：0 高压侧、1 中压侧（三绕组）、2 低压侧。
    // 画在各自的绕组圆里；双绕组只用 0 和 2。
    int windings[3];
    // 双网元件 A网、B网的状态（NetState）。缺省都是正常：编辑画面和图元库里画绿色。
    int netStates[2];
    // 新能源动态元件（isGauge）：主测点的值（SOC 百分数、出力、风向角度、辐照度）、辅助测点的值
    // （储能充放电功率、风速）和量程（额定容量、辐照度上限，0 表示不画比例；储能是额定功率，只定
    // 充放电箭头的快慢）；没有值时按没数据画。
    // 写在元件上的字取 text（主值）和 subText（辅助值），已按显示格式和单位排好。
    double gaugeValue;
    double gaugeAux;
    double gaugeMax;
    // 表盘、棒图的量程下限：0 时从 0 画到 gaugeMax；小于 0 时按正负两向画（零点在中间，值弧、
    // 柱从零点往两边走）。值超出 [gaugeMin, gaugeMax] 时在超出的那一端画告警红三角、读数换告警红。
    double gaugeMin;
    bool gaugeHasValue;
    bool gaugeHasAux;
    // 动画的相位（度，一圈 360）：风机叶片的转角，储能充放电箭头、光伏板光带、潮流方向箭杆里的
    // 人字走一格是一圈。
    // 运行画面按 gaugeAnimationRate 推，编辑画面和图元库里是示意值（gaugeSample）。
    qreal animAngle;
    // 遥测越限标记：遥测显示（6001）、遥调（6003）的数码管窗换告警红底白字；表盘、棒图、潮流方向
    // （6006～6008）的值弧、柱、箭头和读数换告警红；主变档位（6009）越限或档位不在 1～最高档时
    // 数码管字换告警红、窗框描红。闪烁由画面整个隐现。
    bool overLimit;
};

// 矢量绘制。全部用 QPainterPath、直线、弧线和圆，不用位图，不用框加文字代替图形。
// 图形按 GB/T 4728 的电气简图符号和厂站监控画面的惯例画。
class ARP_SYMBOLS_EXPORT SymbolRenderer
{
public:
    // 双网元件（装置、交换机、计算机）：面板里自己写名称、型号，不另挂名称标注。
    static bool isDualNet(SymbolKind kind);
    // 动态元件：新能源（储能 SOC、光伏出力、风机出力、风向、日照）和四遥显示的监视元件（潮流方向、
    // 圆形表盘、模拟量棒图、主变档位）。按 SymbolLook 的 gauge* 画，表盘、棒图、潮流越限时看 overLimit。
    static bool isGauge(SymbolKind kind);
    // 图元库和编辑画面上画新能源动态元件用的示意值（SOC 65%、出力过半、西南风……），在 base 上改。
    static SymbolLook gaugeSample(SymbolKind kind, const SymbolLook &base);
    // 运行画面上会动的动态元件：风机出力（叶片转）、储能 SOC（充放电箭头走）、光伏出力（板上
    // 光带扫过）、潮流方向（箭杆里的人字往箭头那头走）。
    static bool isAnimatedGauge(SymbolKind kind);
    // 按功率定的动画速度：每秒走几圈 animAngle，不动时 0。风机按出力、光伏按出力、储能按充放电
    // 功率的绝对值、潮流方向按功率的绝对值，各自占量程 gaugeMax（额定容量、额定功率）的比例；没填
    // 量程时取固定的中间速度（用户 2026-12-04「是否考虑按时间功率改变动画」）。
    static qreal gaugeAnimationRate(SymbolKind kind, const SymbolLook &look);
    // 风向元件读数里的八方位名（北风、东北风……）：degrees 从正北顺时针，任意正负角度都折到
    // 0～360；NaN、±Inf（采集坏值）返回空串。
    static QString windDirectionName(double degrees);
    // 把种类 kind 在状态 state 下画进 rect。rect 的宽高按设计坐标 0 到 100 拉伸，端子坐标与之对应。
    // 目录型图元（远方就地、遥测显示等）只画其中的标注图形，外框与名称由调用方画。
    static void paint(QPainter *painter,
                      SymbolKind kind,
                      SymbolState state,
                      const QRectF &rect,
                      const SymbolLook &look = SymbolLook());

    // 名称标注，单独画，不属于图形本身。调用方决定是否显示。文字放不下时缩小或换行。
    static void paintName(QPainter *painter,
                          const QRectF &rect,
                          const QString &name,
                          const SymbolLook &look = SymbolLook());
    // paintName 用 base 字体（画时是画笔的字体，一般就是程序字体）画出的文字实际占的矩形。
    // 鼠标命中只认这块，不认 rect 里没有字的空白。
    static QRectF nameBounds(const QRectF &rect, const QString &name, const QFont &base);

    // 是否为目录型标注图元（远方就地、遥测显示等）。
    static bool isCatalogMark(SymbolKind kind);
    // 图形本体在 rect 里贴身的范围（同通讯中断白底块、检修黄底块，不含伸到端子的引线）；没列本体
    // 范围的图元是整个 rect。刀闸类取分位斜开刀片的外包（底块只在分位时铺这么宽），挂牌角标
    // 分合变位时不跳。运行画面的挂牌角标贴着它的右上角。
    static QRectF bodyRect(SymbolKind kind, const QRectF &rect, bool handcart);

    // 光字牌的牌面：rect 去掉四周凸边框剩下的矩形。名称标注把信号描述写在这里面。
    static QRectF annunciatorFace(const QRectF &rect);

    // 变压器各侧的缺省接线方式（WindingConnection），按高、中、低压侧写进 windings[0..2]，
    // 不是变压器的三侧都写 WindingNone。组态新放的变压器和样例画面都按它取（sld-style 第 3 节）。
    static void defaultWindings(SymbolKind kind, int windings[3]);
};

} // namespace symbols
} // namespace arp

#endif
