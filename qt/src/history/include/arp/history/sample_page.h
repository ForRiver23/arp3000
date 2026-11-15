#ifndef ARP_HISTORY_SAMPLE_PAGE_H
#define ARP_HISTORY_SAMPLE_PAGE_H

#include "arp/history/sample_data.h"
#include "arp/history/table_output.h"

#include <QDateTime>
#include <QList>
#include <QWidget>

#include <memory>

class QAbstractItemModel;
class QButtonGroup;
class QComboBox;
class QLabel;
class QPushButton;
class QTableView;
class QTableWidget;

namespace arp {
namespace db {
class Database;
}
namespace hisstore {
class QueryWorker;
}

namespace history {

class PointTree;
class RangeBar;
class SampleTableModel;

/*
 * 历史查询的「采样值」页（docs/ui/history-query.md 第 2.1 节）。左边选点树（最多 kMaxSamplePoints 个），
 * 右边时间、粒度和取值、查询、导出、打印、转到曲线；表格每个点两列（值、品质），原始粒度下沿用的值淡显，
 * 品质不正常的用通讯中断色；表尾每点一行统计，越限次数与时长按 scada 的越限记录算。
 * 数据经 hisstore 的 HistoryQuery：原始粒度多登记一次读原始点；分钟、小时、日粒度用 hisstore 的
 * 按桶聚合逐段读、一遍算（不把原始点读进内存）。查询和越限记录在 hisstore 的 QueryWorker 里跑
 * （工作线程用自己的连接），界面不卡；查询键是后台跑，runQuery 是等它跑完（自检、脚本用）。
 */
class SamplePage : public QWidget {
    Q_OBJECT

public:
    explicit SamplePage(QWidget *parent = nullptr);
    ~SamplePage() override;

    /* 库由宿主持有：登记清单在这条连接上读，历史数据和越限记录由工作线程按它的配置另开连接读。 */
    void setDatabase(db::Database *db);
    PointTree *pointTree() const;
    void setRange(const QDateTime &from, const QDateTime &to);
    void setGranularity(Granularity granularity);
    void setBucketValue(BucketValue value);
    /* 曲线查询接上时显示「转到曲线」。 */
    void setCurveAvailable(bool available);

    /* 后台查询（查询键）：参数不对时 error 写原因并返回假；查完界面自己更新。 */
    bool startQuery(QString *error);
    /* 查询并等它查完，不弹框：失败时 error 写原因，界面最下一行也写。 */
    bool runQuery(QString *error);
    /* 有后台查询还没回来。 */
    bool isQuerying() const;
    QAbstractItemModel *tableModel() const;
    QList<PointStats> stats() const;
    QString statusText() const;
    OutputTable outputTable() const;
    bool exportCsv(const QString &path, QString *error) const;

signals:
    void curveRequested(const QList<qint64> &registrationIds, const QDateTime &from,
                        const QDateTime &to, int granularity);

private:
    QWidget *buildControls();
    Granularity granularity() const;
    BucketValue bucketValue() const;
    bool checkRange(const QList<HTDAYSTORE> &points, QString *error) const;
    struct Pending;
    void applyQuery(bool ok, const QString &error);
    void onQueryFinished(quint64 ticket, bool ok, const QString &error);
    void fillStats();
    void setStatus(const QString &text, bool problem);
    void onExport();
    void onPrint();

    hisstore::QueryWorker *m_worker;
    quint64 m_pendingTicket;
    std::shared_ptr<Pending> m_pending;
    PointTree *m_tree;
    RangeBar *m_range;
    QButtonGroup *m_granularity;
    QComboBox *m_value;
    QPushButton *m_curve;
    QTableView *m_table;
    QTableWidget *m_stats;
    QLabel *m_status;
    SampleTableModel *m_model;
    QList<HTDAYSTORE> m_points;
    QList<PointStats> m_pointStats;
    QDateTime m_queriedFrom;
    QDateTime m_queriedTo;
    Granularity m_queriedGranularity;
};

}  // namespace history
}  // namespace arp

#endif
