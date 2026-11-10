#ifndef ARP_RUN_ALARM_WINDOW_H
#define ARP_RUN_ALARM_WINDOW_H

#include <QWidget>

class QTableWidget;

class AlarmWindow : public QWidget {
    Q_OBJECT
public:
    explicit AlarmWindow(QWidget *parent = 0);

    bool hasUnrestored() const;
    int unrestoredCount() const;
    void loadSampleAlarms();

private:
    QTableWidget *m_table;
};

#endif
