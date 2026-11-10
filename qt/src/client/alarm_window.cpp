#include "alarm_window.h"

#include "run_palette.h"

#include <QAbstractItemView>
#include <QHeaderView>
#include <QLabel>
#include <QTableWidget>
#include <QVBoxLayout>

AlarmWindow::AlarmWindow(QWidget *parent)
    : QWidget(parent),
      m_table(0)
{
    setObjectName(QStringLiteral("alarm.window"));
    setWindowTitle(tr("告警窗口"));

    QLabel *caption = new QLabel(tr("未复归告警（颜色只作辅助，以文字为准）"), this);
    caption->setWordWrap(true);

    m_table = new QTableWidget(this);
    m_table->setObjectName(QStringLiteral("alarm.table"));
    m_table->setColumnCount(4);
    m_table->setHorizontalHeaderLabels(QStringList()
                                       << tr("对象")
                                       << tr("事件")
                                       << tr("状态")
                                       << tr("值"));
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->verticalHeader()->setVisible(false);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setAlternatingRowColors(true);

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(run_palette::gap(), run_palette::gap(), run_palette::gap(), run_palette::gap());
    root->addWidget(caption);
    root->addWidget(m_table, 1);

    loadSampleAlarms();
}

int AlarmWindow::unrestoredCount() const
{
    if (m_table == 0) {
        return 0;
    }
    int count = 0;
    for (int row = 0; row < m_table->rowCount(); ++row) {
        QTableWidgetItem *item = m_table->item(row, 2);
        if (item != 0 && item->data(Qt::UserRole).toInt() == 1) {
            ++count;
        }
    }
    return count;
}

bool AlarmWindow::hasUnrestored() const
{
    return unrestoredCount() > 0;
}

void AlarmWindow::loadSampleAlarms()
{
    m_table->setRowCount(0);
    struct Row {
        const char *object;
        const char *event;
        int unrestored;
        const char *value;
    };
    const Row rows[] = {
        {"线路电流", "越上限", 1, "▲ 420 安"},
        {"10 千伏 I 母电压", "越下限", 1, "▼ 9.6 千伏"},
        {"系统频率", "越上限", 0, "50.0 赫兹"},
    };
    const int count = int(sizeof(rows) / sizeof(rows[0]));
    m_table->setRowCount(count);
    for (int i = 0; i < count; ++i) {
        const bool open = rows[i].unrestored == 1;
        QTableWidgetItem *object = new QTableWidgetItem(tr(rows[i].object));
        QTableWidgetItem *event = new QTableWidgetItem(tr(rows[i].event));
        QTableWidgetItem *state = new QTableWidgetItem(open ? tr("未复归") : tr("已恢复"));
        QTableWidgetItem *value = new QTableWidgetItem(tr(rows[i].value));
        state->setData(Qt::UserRole, rows[i].unrestored);
        if (open) {
            const QColor bg = QString::fromUtf8(rows[i].event).contains(QString::fromUtf8("下限"))
                                  ? run_palette::lowBg()
                                  : run_palette::alarmBg();
            const QColor fg = QString::fromUtf8(rows[i].event).contains(QString::fromUtf8("下限"))
                                  ? run_palette::lowFg()
                                  : run_palette::alarmFg();
            event->setBackground(bg);
            event->setForeground(fg);
            state->setBackground(bg);
            state->setForeground(fg);
            value->setBackground(bg);
            value->setForeground(fg);
        }
        m_table->setItem(i, 0, object);
        m_table->setItem(i, 1, event);
        m_table->setItem(i, 2, state);
        m_table->setItem(i, 3, value);
    }
    m_table->resizeColumnsToContents();
}
