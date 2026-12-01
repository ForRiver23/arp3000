#ifndef ARP_CLIENT_ALARM_MODEL_H
#define ARP_CLIENT_ALARM_MODEL_H

#include <QAbstractTableModel>
#include <QDateTime>
#include <QList>
#include <QString>

namespace arp {
namespace client {

// 告警分类，次序就是告警窗底部页签的次序（docs/ui/alarm-window.md 第 4、5 节）。
// Overview 是汇总页签，不是事件自己的分类。
enum class AlarmCategory {
    Overview,
    Cos,
    Soe,
    Operation,
    Protection,
    Vqc,
    Wufang,
    SystemComm,
    OverLimit,
    Forecast,
    Notice,
    Accident
};

const int kAlarmCategoryCount = 12;

AlarmCategory alarmCategoryAt(int index);
// 页签上的名称，如「COS」「系统通讯」。
QString alarmCategoryTitle(AlarmCategory category);
// 表格「类别」列的文字，如「遥信变位」「系统事件」。
QString alarmCategoryKind(AlarmCategory category);

struct AlarmEvent {
    qint64 id = 0;
    QDateTime time;
    QString siteName;
    QString bayName;
    QString text;
    AlarmCategory category = AlarmCategory::SystemComm;
    bool acked = false;
    /* 遥信变位、SOE 的遥信点号（HTCOSLOG.YXID、HTSOELOG.YXID）；点画面上的图元确认时按它找告警。 */
    qint64 signalId = 0;
};

// 告警列表模型：全部事件、按分类过滤、确认、暂停、排序。界面只依赖它；
// 事件来源（实时库、事件表）以后由告警流接入，调用 addEvent 即可。
class AlarmModel : public QAbstractTableModel {
    Q_OBJECT

public:
    enum Column { ColState, ColTime, ColSite, ColBay, ColText, ColKind, ColCount };

    explicit AlarmModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;
    void sort(int column, Qt::SortOrder order = Qt::AscendingOrder) override;

    static const int kDefaultMaxEvents = 20000;

    // 暂停时新事件只进待插队列并计数，恢复后补入。
    void addEvent(AlarmEvent event);
    // 批量插入一批新事件，只触发一次模型重置与计数刷新，并按上限淘汰最旧的已确认记录。
    void addEvents(const QList<AlarmEvent> &events);
    void setMaxEvents(int maxEvents);
    int maxEvents() const { return m_maxEvents; }
    /* 清空全部事件（接入真实配置库事件流前清掉离线的合成样例）。 */
    void clear();
    void setPaused(bool paused);
    bool paused() const { return m_paused; }
    int pendingCount() const { return m_pending.size(); }

    void setFilter(AlarmCategory category);
    AlarmCategory filter() const { return m_filter; }

    void ackRow(int row);
    void ackAllVisible();
    /* 按事件号确认（确认写库成功的那些），不在列表里的、已确认的不管。 */
    void ackIds(const QList<qint64> &ids);
    /* 这些遥信点的未确认告警（不论在不在当前分类）全部确认；返回确认了的事件号。 */
    QList<qint64> ackSignals(const QList<qint64> &signalIds);
    /* 全部未确认告警（含暂停期间待插入的）确认；signalsOnly 为真时只确认遥信变位类（带遥信点的），
     * 画面控件的「全站清闪」用，为假时全部（「全站总复归」）。返回确认了的事件号。 */
    QList<qint64> ackAll(bool signalsOnly);
    /* 还没确认的事件号（含暂停时攒着的），只看不改；signalsOnly 只要遥信的。 */
    QList<qint64> unackedIds(bool signalsOnly) const;
    /* 这些遥信点的未确认告警（含暂停期间待插入的），按时间先后。主接线图的悬停信息卡用。 */
    QList<AlarmEvent> unackedOfSignals(const QList<qint64> &signalIds) const;
    /* 按事件 id 找可见行，找不到返回 -1；idAtRow 反过来，越界返回 0。 */
    int rowOfId(qint64 id) const;
    qint64 idAtRow(int row) const;

    // 计数按分类；Overview 汇总全部。暂停期间待插入的事件也计入未确认。
    int unackedCount(AlarmCategory category) const;
    int ackedCount(AlarmCategory category) const;

    QList<AlarmEvent> visibleEvents() const;

    // 列表时间格式：毫秒前用冒号，与示例一致。
    static QString timeText(const QDateTime &time);

signals:
    void countsChanged();

private:
    void rebuildVisible();
    void trimToLimit(QList<AlarmEvent> *list) const;
    bool matches(const AlarmEvent &event, AlarmCategory category) const;

    QList<AlarmEvent> m_all;
    QList<AlarmEvent> m_pending;
    QList<int> m_visible;
    AlarmCategory m_filter;
    bool m_paused;
    int m_sortColumn;
    Qt::SortOrder m_sortOrder;
    qint64 m_nextId;
    int m_maxEvents;
};

} // namespace client
} // namespace arp

#endif
