#ifndef ARP_CANVAS_MOCK_CANVAS_DATA_H
#define ARP_CANVAS_MOCK_CANVAS_DATA_H

#include "arp/canvas/export.h"

#include "arp/symbols/symbol_kind.h"
#include "canvas_document.h"
#include "signal_point_records.h"

#include <QList>
#include <QMap>
#include <QString>

namespace arp {
namespace canvas {

// 样例主接线图上的跳转按钮。目标尚未确定，targetId 为 0。
struct SampleJumpButton {
    QString buttonName;
    qint64 targetId = 0;
};

// 合成样例：测试光伏电站（合成样例，不对应任何现场站）。
class ARP_CANVAS_EXPORT MockCanvasData {
public:
    /* 第 1 张示例画面「测试站」主接线图（画面号 1，1920 × 1000）：标题条、三张画面的跳转按钮、
     * 全站事故总灯，110 kV / 35 kV 主接线，各间隔的量测显示。 */
    static void fillSampleDocument(CanvasDocument *document);
    /* 第 2 张示例画面「全站运行监视总览」（画面号 2，1920 × 1000）：标题条、三张画面的跳转按钮，
     * 主要运行遥测表格、关键开关位置表格、遥控和遥调按钮，光伏出力、主变档位、35 kV 母线电压表盘、
     * 潮流方向、三块遥测数码管，六根模拟量棒图、实时曲线和今日历史曲线。只关联
     * fillSamplePointTables 里的点。 */
    static void fillSampleOverviewDocument(CanvasDocument *document);
    /* 第 3 张示例画面「新能源与站控监视」（画面号 3，1920 × 1000）：标题条、跳转按钮，储能 SOC、
     * 风机出力、风向、日照、逐时出力统计图，监控主机、交换机、测控装置的 A/B 双网，六块光字牌，
     * 系统时间、网络状态、远方就地、AVC 投入退出、五防、软硬压板。新能源、双网、运行状态、压板和
     * 四块光字牌关联 fillMonitorPointTables 的测试点，其余关联 fillSamplePointTables 的点。 */
    static void fillSampleMonitorDocument(CanvasDocument *document);
    /* 样例画面的文件名。SIGNDATA 的挂牌按它匹配。 */
    static QString pictureFileName();
    static QString overviewPictureFileName();
    static QString monitorPictureFileName();
    /* 三张示例画面的画面号（PICFILEINFO.PICID），跳转按钮按它跳。 */
    static const qint64 kMainPictureId = 1;
    static const qint64 kOverviewPictureId = 2;
    static const qint64 kMonitorPictureId = 3;
    static void fillSamplePointTables(QList<RtAnalogRow> *analog,
                                      QList<RtDigitalRow> *digital,
                                      QList<RtControlRow> *control,
                                      QList<RtPowerRow> *power,
                                      QList<ArpSetRow> *set);
    /* 第 3 张画面另用的测试点（储能、风机、测风塔、辐照度遥测，远方就地、五防、AVC、软硬压板、
     * A/B 双网、保护告警遥信）：站级（BAYID、EQUIPID、UNITID 为 0，同全站事故总），信号号接在
     * fillSamplePointTables 各表之后连续编号，POINTID 与信号号同值，REALVALUE 是初值。
     * 不在 fillSamplePointTables 里：写库预置和 104 测试库要另外追加这些点（主线）。 */
    static void fillMonitorPointTables(QList<RtAnalogRow> *analog, QList<RtDigitalRow> *digital);
    // 样例各图元的初始位置态，键为图元 id；只用于画面，不入库。
    static QMap<QString, symbols::SymbolState> sampleElementStates(const CanvasSceneData &data);
    static QList<SampleJumpButton> sampleJumpButtons();
};

} // namespace canvas
} // namespace arp

#endif
