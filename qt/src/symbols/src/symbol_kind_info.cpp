#include "arp/symbols/symbol_kind_info.h"

#include <QCoreApplication>

namespace arp {
namespace symbols {

namespace {

// 端子方向。y 轴向下，所以上方是 (0,-1)。
const QPointF kUp(0.0, -1.0);
const QPointF kDown(0.0, 1.0);
const QPointF kLeft(-1.0, 0.0);
const QPointF kRight(1.0, 0.0);

SymbolTerminal terminal(qreal x, qreal y, const QPointF &dir)
{
    SymbolTerminal t;
    t.pos = QPointF(x, y);
    t.dir = dir;
    return t;
}

// 竖向元件的上下两端，最常用。
QVector<SymbolTerminal> topBottom()
{
    QVector<SymbolTerminal> v;
    v.append(terminal(0.5, 0.0, kUp));
    v.append(terminal(0.5, 1.0, kDown));
    return v;
}

QVector<SymbolTerminal> topOnly()
{
    QVector<SymbolTerminal> v;
    v.append(terminal(0.5, 0.0, kUp));
    return v;
}

// 母线：0 左端、1 右端；2 到 6 为上侧分接，x 取 0.1、0.3、0.5、0.7、0.9；7 到 11 为下侧分接，同样五点。
QVector<SymbolTerminal> busTerminals()
{
    QVector<SymbolTerminal> v;
    v.append(terminal(0.0, 0.5, kLeft));
    v.append(terminal(1.0, 0.5, kRight));
    const qreal taps[] = {0.1, 0.3, 0.5, 0.7, 0.9};
    for (int i = 0; i < 5; ++i) {
        v.append(terminal(taps[i], 0.0, kUp));
    }
    for (int i = 0; i < 5; ++i) {
        v.append(terminal(taps[i], 1.0, kDown));
    }
    return v;
}

SymbolKindInfo makeInfo(SymbolKind kind,
                        int graType,
                        qint64 grpId,
                        const char *name,
                        const char *remark,
                        const char *shortName,
                        qreal width,
                        qreal height,
                        int stateCount,
                        const QVector<SymbolTerminal> &terminals)
{
    SymbolKindInfo info;
    info.kind = kind;
    info.graType = graType;
    info.grpId = grpId;
    info.name = QCoreApplication::translate("arp::symbols::SymbolKindTable", name);
    // REMARK 是写进 SYMBOLFILEINFO.REMARK 的缺省备注（含「绑:表.列」这类绑点说明），是库里的数据，
    // 不是界面文字，不经翻译。
    info.remark = QString::fromUtf8(remark);
    info.shortName = QString::fromLatin1(shortName);
    info.size = QSizeF(width, height);
    info.stateCount = stateCount;
    info.terminals = terminals;
    info.baseKind = kind;
    return info;
}

// 横向图元：取竖向那个的名称、类型和状态数，端子换到左右两端。
SymbolKindInfo makeHorizontal(const SymbolKindInfo &vertical, SymbolKind kind)
{
    SymbolKindInfo info = vertical;
    info.kind = kind;
    info.name = vertical.name + QCoreApplication::translate("arp::symbols::SymbolKindTable", "（横向）");
    info.baseKind = vertical.kind;
    info.terminals.clear();
    for (int i = 0; i < vertical.terminals.size(); ++i) {
        const SymbolTerminal &t = vertical.terminals.at(i);
        // 逆时针转 90°：上端到左边，下端到右边。
        info.terminals.append(terminal(t.pos.y(), 1.0 - t.pos.x(), QPointF(t.dir.y(), -t.dir.x())));
    }
    return info;
}

QList<SymbolKindInfo> buildTable()
{
    QList<SymbolKindInfo> t;
    const QVector<SymbolTerminal> none;
    const QVector<SymbolTerminal> bothEnds = topBottom();

    // 一次设备。GRATYPE 与 GRAID 同值，沿用 draw 样例与画布调色板已写库的编号。
    t.append(makeInfo(SymbolKindBreaker, 1, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "断路器"), "一次设备", "CB", 56, 56, 3, bothEnds));
    t.append(makeInfo(SymbolKindDisconnector, 2, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "隔离开关"), "一次设备", "DS", 56, 56, 3, bothEnds));
    t.append(makeInfo(SymbolKindEarthingSwitch, 3, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "接地刀闸"), "一次设备", "GND", 48, 48, 3, topOnly()));
    t.append(makeInfo(SymbolKindTransformer2, 4, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "双绕组变压器"), "一次设备", "TF", 72, 72, 1, bothEnds));
    {
        QVector<SymbolTerminal> v;
        v.append(terminal(0.5, 0.0, kUp));
        v.append(terminal(0.35, 1.0, kDown));
        v.append(terminal(0.65, 1.0, kDown));
        t.append(makeInfo(SymbolKindTransformer3, 5, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "三绕组变压器"), "一次设备", "TF3", 80, 80, 1, v));
    }
    // 母线默认长 480、厚 6（与 2 的连线成 3:1，sld-style 第 5 节），分接点间隔 96。长度由绘制方按
    // 矩形拉伸。
    // 一次设备的缺省尺寸按 8 的网格分级、都是正方形（圆不拉成椭圆，端子中心落在整数格上；
    // sld-style 第 4.1 节）：主变类 80、72，手车、站用变、新能源与电源类 64，开关类 56，其余 48。
    t.append(makeInfo(SymbolKindBusbar, 6, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "母线"), "一次设备", "BUS", 480, 6, 1, busTerminals()));
    t.append(makeInfo(SymbolKindCurrentTransformer, 7, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "电流互感器"), "一次设备", "CT", 48, 48, 1, bothEnds));
    t.append(makeInfo(SymbolKindVoltageTransformer, 8, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "电压互感器"), "一次设备", "PT", 48, 48, 1, bothEnds));
    t.append(makeInfo(SymbolKindArrester, 9, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "避雷器"), "一次设备", "LA", 48, 48, 1, topOnly()));
    t.append(makeInfo(SymbolKindCapacitor, 10, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "电容器"), "一次设备", "CAP", 48, 48, 1, bothEnds));
    t.append(makeInfo(SymbolKindReactor, 11, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "电抗器"), "一次设备", "RX", 48, 48, 1, bothEnds));
    t.append(makeInfo(SymbolKindGenerator, 12, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "发电机"), "一次设备", "GEN", 64, 64, 1, bothEnds));

    // 新能源。
    t.append(makeInfo(SymbolKindPhotovoltaic, 13, kGrpNewEnergy, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "光伏"), "光伏方阵", "PV", 64, 64, 1, bothEnds));
    {
        QVector<SymbolTerminal> v;
        v.append(terminal(0.5, 1.0, kDown));
        t.append(makeInfo(SymbolKindWind, 14, kGrpNewEnergy, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "风电"), "风力发电机", "WT", 64, 64, 1, v));
    }
    t.append(makeInfo(SymbolKindStorage, 15, kGrpNewEnergy, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "储能"), "储能电池", "ES", 64, 64, 1, bothEnds));
    t.append(makeInfo(SymbolKindInverter, 16, kGrpNewEnergy, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "逆变器"), "直交变换", "INV", 64, 64, 1, bothEnds));
    t.append(makeInfo(SymbolKindSvg, 17, kGrpNewEnergy, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "SVG"), "静止无功发生器", "SVG", 64, 64, 1, bothEnds));
    t.append(makeInfo(SymbolKindBoxTransformer, 18, kGrpNewEnergy, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "箱变"), "箱式变压器", "BOX", 64, 64, 1, bothEnds));
    t.append(makeInfo(SymbolKindCombinerBox, 26, kGrpNewEnergy, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "汇流箱"), "光伏汇流", "CBOX", 48, 48, 1, bothEnds));
    t.append(makeInfo(SymbolKindPcs, 19, kGrpNewEnergy, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "储能变流器"), "交直流双向变换", "PCS", 64, 64, 1, bothEnds));
    // 新能源动态元件：按关联的遥测画，没有端子，GRATYPE 为 0。
    t.append(makeInfo(SymbolKindStorageSoc, 0, kGrpNewEnergy, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "储能SOC"), "荷电状态;绑:RTANALOG.YCSIGNALID", "", 110, 150, 1, none));
    t.append(makeInfo(SymbolKindPvOutput, 0, kGrpNewEnergy, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "光伏出力"), "有功出力;绑:RTANALOG.YCSIGNALID", "", 170, 110, 1, none));
    t.append(makeInfo(SymbolKindWindOutput, 0, kGrpNewEnergy, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "风机出力"), "有功出力;绑:RTANALOG.YCSIGNALID", "", 130, 150, 1, none));
    t.append(makeInfo(SymbolKindWindDirection, 0, kGrpNewEnergy, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "风向"), "风向角度;绑:RTANALOG.YCSIGNALID", "", 140, 150, 1, none));
    t.append(makeInfo(SymbolKindIrradiance, 0, kGrpNewEnergy, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "日照"), "辐照度;绑:RTANALOG.YCSIGNALID", "", 150, 150, 1, none));

    // 一次设备补充。
    t.append(makeInfo(SymbolKindDcPanel, 27, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "直流屏"), "一次设备", "DC", 64, 64, 1, bothEnds));
    t.append(makeInfo(SymbolKindFeeder, 28, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "馈线"), "一次设备", "FDR", 48, 48, 1, bothEnds));
    t.append(makeInfo(SymbolKindBayDoor, 29, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "网门"), "开/闭", "GATE", 48, 48, 1, none));
    t.append(makeInfo(SymbolKindGroundWire, 30, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "地线"), "与接地刀闸分开", "EGND", 48, 48, 1, topOnly()));
    const SymbolKindInfo handcart = makeInfo(SymbolKindHandcart, 31, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "手车开关"), "一次设备;手车断路器", "HC", 64, 64, 3, bothEnds);
    t.append(handcart);
    t.append(makeInfo(SymbolKindStationTransformer, 52, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "站用变"), "绕组数为 2", "SVT", 64, 64, 1, bothEnds));
    t.append(makeInfo(SymbolKindGroundingTransformer, 53, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "接地变"), "绕组数为 2", "GTF", 64, 64, 1, topOnly()));
    t.append(makeInfo(SymbolKindOltcTransformer, 54, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "有载调压"), "绕组数为 2", "OLTC", 72, 72, 1, bothEnds));
    // 厂站高频补充（2026-11-29）。负荷开关同隔离开关有分、合、不定三态；双分裂变压器上高压、
    // 下左低压 1、下右低压 2，端子同三绕组变压器。
    t.append(makeInfo(SymbolKindFuse, 32, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "熔断器"), "一次设备", "FU", 48, 48, 1, bothEnds));
    const SymbolKindInfo loadSwitch = makeInfo(SymbolKindLoadSwitch, 33, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "负荷开关"), "一次设备", "LBS", 56, 56, 3, bothEnds);
    t.append(loadSwitch);
    {
        QVector<SymbolTerminal> v;
        v.append(terminal(0.5, 0.0, kUp));
        v.append(terminal(0.35, 1.0, kDown));
        v.append(terminal(0.65, 1.0, kDown));
        t.append(makeInfo(SymbolKindSplitTransformer, 34, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "双分裂变压器"), "绕组数为 3;低压双分裂", "STF", 80, 80, 1, v));
    }
    t.append(makeInfo(SymbolKindAutoTransformer, 35, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "自耦变压器"), "绕组数为 2", "ATF", 72, 72, 1, bothEnds));
    t.append(makeInfo(SymbolKindArcSuppressionCoil, 36, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "消弧线圈"), "中性点接地", "ASC", 48, 48, 1, topOnly()));
    t.append(makeInfo(SymbolKindGroundingResistor, 37, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "接地电阻"), "中性点接地", "GR", 48, 48, 1, topOnly()));
    t.append(makeInfo(SymbolKindMotor, 38, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "电动机"), "一次设备", "M", 48, 48, 1, topOnly()));
    t.append(makeInfo(SymbolKindLoad, 39, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "负荷"), "一般负荷", "LD", 48, 48, 1, topOnly()));
    t.append(makeInfo(SymbolKindWaveTrap, 40, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "阻波器"), "高频阻波", "LWT", 48, 48, 1, bothEnds));
    t.append(makeInfo(SymbolKindSvc, 41, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "SVC"), "静止无功补偿器", "SVC", 64, 64, 1, bothEnds));
    t.append(makeInfo(SymbolKindCharger, 42, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "充电机"), "交流变直流", "CHG", 64, 64, 1, bothEnds));
    t.append(makeInfo(SymbolKindBatteryBank, 43, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "蓄电池组"), "直流电源", "BAT", 64, 64, 1, bothEnds));
    t.append(makeInfo(SymbolKindDieselGenerator, 44, kGrpPrimary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "柴油发电机"), "备用电源", "DG", 64, 64, 1, topOnly()));

    // 横向的开关，紧跟在一次设备后面，图元库里和竖向的同组。
    t.append(makeHorizontal(t.at(0), SymbolKindBreakerHorizontal));
    t.append(makeHorizontal(t.at(1), SymbolKindDisconnectorHorizontal));
    t.append(makeHorizontal(t.at(2), SymbolKindEarthingSwitchHorizontal));
    t.append(makeHorizontal(handcart, SymbolKindHandcartHorizontal));
    t.append(makeHorizontal(loadSwitch, SymbolKindLoadSwitchHorizontal));

    // 曲线统计。GRATYPE 为 301 到 303。
    // 放到画面上是一张完整的图表，缺省 440×240（用户 2026-11-17 定 480×280，2026-11-30 按 8 的网格
    // 收到 440×240，1366×768 的半屏也放得下两张）。
    t.append(makeInfo(SymbolKindRealtimeCurve, 301, kGrpCurveStat, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "实时曲线"), "曲线", "", 440, 240, 1, none));
    t.append(makeInfo(SymbolKindHistCurve, 302, kGrpCurveStat, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "历史曲线"), "曲线", "", 440, 240, 1, none));
    t.append(makeInfo(SymbolKindStatChart, 303, kGrpCurveStat, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "统计图"), "棒图;最大;最小;平均", "", 440, 240, 1, none));

    // 二次。GRATYPE 为 0，按 GRAID 区分。
    t.append(makeInfo(SymbolKindAnnunciatorPanel, 0, kGrpSecondary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "光字牌"), "别名:光子牌;绑:RTDIGITAL.YXID", "", 84, 36, 1, none));
    t.append(makeInfo(SymbolKindSignalLamp, 0, kGrpSecondary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "信号灯"), "绑:RTDIGITAL.YXID", "", 36, 36, 1, none));
    t.append(makeInfo(SymbolKindSoftStrap, 0, kGrpSecondary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "软压板"), "绑:RTDIGITAL.YXID,ARPSET.YSSIGNALID", "", 56, 24, 3, none));
    t.append(makeInfo(SymbolKindHardStrap, 0, kGrpSecondary, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "硬压板"), "绑:RTDIGITAL.YXID,ARPSET.YSSIGNALID", "", 28, 48, 3, none));

    // 运行状态与四遥显示。标注型图元，GRATYPE 为 0。
    t.append(makeInfo(SymbolKindRemoteLocal, 0, kGrpRunStatus, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "远方就地"), "远方/就地", "", 108, 44, 1, none));
    t.append(makeInfo(SymbolKindNetStatus, 0, kGrpRunStatus, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "网络状态"), "断线/正常", "", 88, 36, 1, none));
    // 五防、投入退出按位置画：合为闭锁、投入（红），分为解锁、退出（绿）。
    t.append(makeInfo(SymbolKindInterlock, 0, kGrpRunStatus, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "五防"), "闭锁/解锁;绑:RTDIGITAL.YXID", "", 36, 40, 3, none));
    t.append(makeInfo(SymbolKindInOut, 0, kGrpRunStatus, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "投入退出"), "投入/退出;绑:RTDIGITAL.YXID", "", 76, 32, 3, none));
    t.append(makeInfo(SymbolKindClock, 0, kGrpRunStatus, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "时间"), "系统时间，数码管", "", 180, 28, 1, none));
    // A/B 双网：两路各关联一个遥信（装置 RTUNITINFO.AYXID、BYXID；节点 RTNODEINFO.CARD1YXID、CARD2YXID）。
    t.append(makeInfo(SymbolKindDualNetDevice, 0, kGrpRunStatus, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "双网装置"), "A网/B网;绑:RTUNITINFO.AYXID,BYXID", "", 200, 110, 1, none));
    t.append(makeInfo(SymbolKindDualNetSwitch, 0, kGrpRunStatus, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "双网交换机"), "A网/B网;绑:RTNODEINFO.CARD1YXID,CARD2YXID", "", 200, 110, 1, none));
    t.append(makeInfo(SymbolKindDualNetComputer, 0, kGrpRunStatus, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "双网计算机"), "A网/B网;绑:RTNODEINFO.CARD1YXID,CARD2YXID", "", 200, 110, 1, none));
    t.append(makeInfo(SymbolKindAnalogDisplay, 0, kGrpFourRemote, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "遥测显示"), "实时值、单位和品质", "", 96, 34, 1, none));
    t.append(makeInfo(SymbolKindRemoteControl, 0, kGrpFourRemote, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "遥控"), "合/分，仅形状与绑定，不执行", "", 72, 34, 1, none));
    t.append(makeInfo(SymbolKindSetpoint, 0, kGrpFourRemote, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "遥调"), "设定/升/降", "", 72, 34, 1, none));
    // 信号表格：缺省 8 行，表头一行加 8 行各 24 高（用户 2026-11-23），宽 320。放到画面上按图元宽高画，
    // 不缩放字。
    // 宽高比不到 2:1，免得属性窗、拖拽改尺寸时按母线那样改长度。
    t.append(makeInfo(SymbolKindTelemetryTable, 0, kGrpFourRemote, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "遥测表格"), "信号点描述、实时值、单位", "", 320, 216, 1, none));
    t.append(makeInfo(SymbolKindDigitalTable, 0, kGrpFourRemote, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "遥信表格"), "信号点描述、信号灯", "", 320, 216, 1, none));
    // 动态监视元件（2026-11-29）：按关联的遥测画，没有端子。
    t.append(makeInfo(SymbolKindPowerFlow, 0, kGrpFourRemote, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "潮流方向"), "有功潮流;绑:RTANALOG.YCSIGNALID", "", 112, 42, 1, none));
    t.append(makeInfo(SymbolKindDialGauge, 0, kGrpFourRemote, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "圆形表盘"), "指针仪表;绑:RTANALOG.YCSIGNALID", "", 132, 132, 1, none));
    t.append(makeInfo(SymbolKindBarGauge, 0, kGrpFourRemote, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "模拟量棒图"), "棒图;绑:RTANALOG.YCSIGNALID", "", 72, 156, 1, none));
    t.append(makeInfo(SymbolKindTapChanger, 0, kGrpFourRemote, QT_TRANSLATE_NOOP("arp::symbols::SymbolKindTable", "主变档位"), "分接头档位;绑:RTANALOG.YCSIGNALID", "", 112, 84, 1, none));
    return t;
}

} // namespace

QList<SymbolKindInfo> SymbolKindTable::all()
{
    static const QList<SymbolKindInfo> table = buildTable();
    return table;
}

SymbolKindInfo SymbolKindTable::info(SymbolKind kind)
{
    const QList<SymbolKindInfo> &table = all();
    for (int i = 0; i < table.size(); ++i) {
        if (table.at(i).kind == kind) {
            return table.at(i);
        }
    }
    return SymbolKindInfo();
}

bool SymbolKindTable::contains(SymbolKind kind)
{
    return info(kind).kind != SymbolKindNone;
}

SymbolKind SymbolKindTable::baseKind(qint64 graId)
{
    return info(static_cast<SymbolKind>(graId)).baseKind;
}

int SymbolKindTable::windingCount(SymbolKind kind)
{
    switch (kind) {
    case SymbolKindTransformer2:
    case SymbolKindStationTransformer:
    case SymbolKindGroundingTransformer:
    case SymbolKindOltcTransformer:
    case SymbolKindAutoTransformer:
        return 2;
    case SymbolKindTransformer3:
    case SymbolKindSplitTransformer:
        return 3;
    default:
        break;
    }
    return 0;
}

SymbolState SymbolKindTable::editState(SymbolKind kind)
{
    return info(kind).stateCount >= 3 ? SymbolState::Open : SymbolState::Normal;
}

} // namespace symbols
} // namespace arp
