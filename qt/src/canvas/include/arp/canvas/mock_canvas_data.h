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
    /* 第 1 张示例画面「示例光伏电站」主接线图（画面号 1，1920 × 1000）：标题条、跳到总览的按钮、
     * 全站事故总灯，110 kV / 35 kV 主接线，各间隔的量测显示。 */
    static void fillSampleDocument(CanvasDocument *document);
    /* 第 2 张示例画面「全站运行监视总览」（画面号 2，1920 × 1000）：标题条、返回主接线图的按钮、
     * 主要运行遥测表格、关键开关位置与事故总遥信表格、光伏出力、潮流方向、主变档位、35 kV 母线电压
     * 表盘、历史曲线（844 P、503 P、35 kV Uab）。 */
    static void fillSampleOverviewDocument(CanvasDocument *document);
    /* 样例画面的文件名。SIGNDATA 的挂牌按它匹配。 */
    static QString pictureFileName();
    static QString overviewPictureFileName();
    /* 两张示例画面的画面号（PICFILEINFO.PICID），跳转按钮按它跳。 */
    static const qint64 kMainPictureId = 1;
    static const qint64 kOverviewPictureId = 2;
    static void fillSamplePointTables(QList<RtAnalogRow> *analog,
                                      QList<RtDigitalRow> *digital,
                                      QList<RtControlRow> *control,
                                      QList<RtPowerRow> *power,
                                      QList<ArpSetRow> *set);
    // 样例各图元的初始位置态，键为图元 id；只用于画面，不入库。
    static QMap<QString, symbols::SymbolState> sampleElementStates(const CanvasSceneData &data);
    static QList<SampleJumpButton> sampleJumpButtons();
};

} // namespace canvas
} // namespace arp

#endif
