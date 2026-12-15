#ifndef ARP_TREND_TREND_WINDOW_H
#define ARP_TREND_TREND_WINDOW_H

#include "arp/hisstore/registration_list.h"
#include "arp/history/registrations.h"
#include "arp/history/sample_data.h"
#include "arp/trend/trend_curve.h"
#include "arp/trend/trend_plot.h"

#include <QColor>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QWidget>

#include <memory>

class QButtonGroup;
class QComboBox;
class QLabel;
class QSettings;
class QSplitter;
class QTableWidget;
class QTimer;
class QToolButton;

namespace arp {
namespace db {
class Database;
}
namespace hisstore {
class HistoryBackend;
class QueryWorker;
}
namespace realtime {
class LiveDataSource;
}
namespace history {
class PointTree;
class RangeBar;
}  // namespace history

namespace trend {

/* 粒度：自动（跨度超过 31 天画包络，否则逐点）、原始、分钟（都逐点）、小时统计、日统计。 */
enum class TrendGranularity { Auto, Raw, Minute, HourStats, DayStats };
/* 叠加：选中的曲线再画一条同点别的日期（今日、昨日、上周同日）。 */
enum class Overlay { None, Today, Yesterday, LastWeek };

/*
 * 曲线查询窗口（docs/ui/curve-query.md）。左边选点树（与历史查询共用 history::PointTree，遥测、遥脉同一层级
 * 加类型筛选），右边绘图区（TrendPlot，游标读数是贴着游标的读数卡），下面图例兼统计表。
 *   - 历史：按时间范围读 hisstore（在 hisstore 的 QueryWorker 里后台读，界面不卡）；缩放、平移后
 *     按新范围重读。
 *   - 实时：时间轴右端是现在，窗口长度 10 分钟、1 小时、4 小时、24 小时，每秒取实时断面追加；
 *     开窗时左侧的历史部分读一次。游标固定时暂停滚动。
 * 曲线最多 kMaxCurves 条（含叠加）。遥脉表底回零或换表的那段不计入累计，并在图上标出，不猜量程。
 */
class TrendWindow : public QWidget {
    Q_OBJECT

public:
    enum class Mode { History, Realtime };

    explicit TrendWindow(QWidget *parent = nullptr);
    ~TrendWindow() override;

    /* 配置库由宿主持有：历史登记和单位在这条连接上读；历史数据由 hisstore 的工作线程按它的配置
     * 另开连接读（界面不卡）。 */
    void setDatabase(db::Database *db);
    /* 自检和宿主用：直接给登记、历史后端（不拥有，在工作线程里读，读的时候调用方不要另外动它）
     * 和单位（遥测按 SIGID、遥脉按 SIGID）。 */
    void setSources(const QList<history::HTDAYSTORE> &registrations,
                    hisstore::HistoryBackend *backend, const QHash<qint64, QString> &analogUnits,
                    const QHash<qint64, QString> &powerUnits);
    /* 实时断面（与主接线图同一份），不拥有；为空时实时只能看历史部分。 */
    void setLiveSource(realtime::LiveDataSource *source);
    /* 本机设置，不拥有：换过的曲线颜色记在 trend/color/<登记编号>。不给时只在这次打开期间记住。 */
    void setSettings(QSettings *settings);

    history::PointTree *pointTree() const;
    TrendPlot *plot() const;

    void setRange(const QDateTime &from, const QDateTime &to);
    void setGranularity(TrendGranularity granularity);
    void setOverlay(Overlay overlay);
    void setAligned(bool aligned);
    void setLineStyle(LineStyle style);
    /* 画法里的点：不画、阶梯加点、只画点（与 setLineStyle 合成「画法」下拉框的一项）。 */
    void setPointStyle(PointStyle style);
    /* 换这个登记的曲线颜色，记在本机设置里；color 无效时回到缺省颜色。 */
    void setCurveColor(qint64 registrationId, const QColor &color);
    /* 按当前的点、时间、粒度和叠加重读并等它读完；不弹框（自检、脚本、主接线图打开用）。 */
    bool reload(QString *error);
    /* 同上，后台读，读完界面自己更新（工具栏、选点、缩放平移都走这里）。 */
    void startReload();
    /* 有后台重读还没回来。 */
    bool isLoading() const;
    QList<TrendCurve> curves() const;
    QList<history::PointStats> stats() const;
    QString statusText() const;

    /* 从历史查询「转到曲线」：勾这些登记，换上时间和粒度（history::Granularity 的值）。 */
    void showCurves(const QList<qint64> &registrationIds, const QDateTime &from,
                    const QDateTime &to, int historyGranularity);
    /* 主接线图右键「曲线」：这个点（SIGTYPE、SIGID）当天的曲线，有分钟级登记时用分钟级。 */
    bool showSignal(qint64 sigType, qint64 sigId, QString *error);

    void setMode(Mode mode);
    Mode mode() const;
    void setLiveWindowMinutes(int minutes);
    /* 实时滚动一步：取断面追加，时间轴右端移到 nowMs；游标固定时不动。窗口的定时器每秒调它。 */
    void tickLive(qint64 nowMs);
    bool livePaused() const;

    bool exportCsv(const QString &path, QString *error) const;
    bool savePng(const QString &path, QString *error);
    QString printHtml();

    static const int kMaxCurves = 8;

signals:
    /* 统计表右键「查看数据」：在历史查询的采样值页打开这条登记（history::Granularity 的值）。 */
    void dataRequested(const QList<qint64> &registrationIds, const QDateTime &from,
                       const QDateTime &to, int historyGranularity);

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    QWidget *buildToolbar();
    QWidget *buildBody();
    /* 一次重读：界面线程备好的曲线和参数，工作线程填点和分段（定义在 .cpp）。 */
    struct Load;
    struct EnvelopeRecompute;
    enum class LoadStart { Applied, Submitted, Failed };
    void loadRegistrationsAndUnits();
    LoadStart startLoad(QString *error);
    void applyLoad(bool ok, const QString &error);
    void showLoadFailure(const QString &problem);
    void onLoadFinished(quint64 ticket, bool ok, const QString &error);
    void scheduleEnvelopeRecompute();
    void startEnvelopeRecompute();
    TrendCurve makeCurve(const history::HTDAYSTORE &registration, int index) const;
    DrawMode drawModeFor(qint64 spanMs) const;
    bool checkRange(const QList<history::HTDAYSTORE> &points, qint64 spanMs, QString *error) const;
    int overlayDays() const;
    void refreshStats();
    void fitStatsHeight();
    void refreshPaused();
    void resetView();
    void refreshModeUi();
    void setStatus(const QString &text, bool problem);
    void onRangeRequested(qint64 fromMs, qint64 toMs);
    void onStatsMenu(const QPoint &pos);
    void onExport();
    void onSavePng();
    void onPrint();
    QString unitOf(const history::HTDAYSTORE &registration) const;
    QColor savedColor(qint64 registrationId) const;

    db::Database *m_db;
    hisstore::QueryWorker *m_worker;
    quint64 m_pendingTicket;
    std::shared_ptr<Load> m_pending;
    quint64 m_envelopeTicket;
    std::shared_ptr<EnvelopeRecompute> m_pendingEnvelope;
    realtime::LiveDataSource *m_live;
    QSettings *m_settings;
    /* 这次打开期间换过的颜色（无效色表示恢复了缺省），先于本机设置。 */
    QHash<qint64, QColor> m_colors;
    hisstore::RegistrationList m_registrations;
    QHash<qint64, QString> m_analogUnits;
    QHash<qint64, QString> m_powerUnits;
    history::PointTree *m_tree;
    TrendPlot *m_plot;
    QWidget *m_chartArea;
    QSplitter *m_vertical;
    QTableWidget *m_stats;
    int m_fittedRows;
    int m_fittedHeight;
    QLabel *m_status;
    QLabel *m_paused;
    QButtonGroup *m_modeGroup;
    QWidget *m_historyBar;
    QWidget *m_liveBar;
    history::RangeBar *m_range;
    QComboBox *m_liveWindow;
    QComboBox *m_granularity;
    QComboBox *m_overlay;
    QComboBox *m_align;
    QComboBox *m_style;
    QList<QToolButton *> m_zoomTools;
    QTimer *m_liveTimer;
    QTimer *m_envelopeTimer;
    QList<TrendCurve> m_curves;
    QList<history::PointStats> m_pointStats;
    qint64 m_queryFrom;
    qint64 m_queryTo;
    Mode m_mode;
    mutable bool m_lastExportTruncated;
};

}  // namespace trend
}  // namespace arp

#endif
