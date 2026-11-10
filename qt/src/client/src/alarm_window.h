#ifndef ARP_CLIENT_ALARM_WINDOW_H
#define ARP_CLIENT_ALARM_WINDOW_H

#include <QString>
#include <QWidget>

class QTableWidget;

namespace arp {
namespace client {

/* 告警窗口：列出未复归与已恢复的告警。颜色只作辅助，状态以文字为准。 */
class AlarmWindow : public QWidget {
    Q_OBJECT

public:
    explicit AlarmWindow(QWidget *parent = nullptr);

    bool hasUnrestored() const;
    int unrestoredCount() const;
    void loadSampleAlarms();

private:
    void setSampleRow(int row, const QString &object, const QString &event,
                      bool open, bool low, const QString &value);

    QTableWidget *m_table;
};

} // namespace client
} // namespace arp

#endif
