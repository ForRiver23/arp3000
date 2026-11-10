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
    /* 内存样例。中文源串必须写成 tr() 字面量，lupdate 才能抽取。 */
    m_table->setRowCount(3);
    setSampleRow(0, tr("线路电流"), tr("越上限"), true, false, tr("▲ 420 安"));
    setSampleRow(1, tr("10 千伏 I 母电压"), tr("越下限"), true, true, tr("▼ 9.6 千伏"));
    setSampleRow(2, tr("系统频率"), tr("越上限"), false, false, tr("50.0 赫兹"));
    m_table->resizeColumnsToContents();
}

void AlarmWindow::setSampleRow(int row, const QString &object, const QString &event,
                               bool open, bool low, const QString &value)
{
    QTableWidgetItem *objectItem = new QTableWidgetItem(object);
    QTableWidgetItem *eventItem = new QTableWidgetItem(event);
    QTableWidgetItem *stateItem = new QTableWidgetItem(open ? tr("未复归") : tr("已恢复"));
    QTableWidgetItem *valueItem = new QTableWidgetItem(value);
    stateItem->setData(Qt::UserRole, open ? 1 : 0);
    if (open) {
        const QColor bg = low ? run_palette::lowBg() : run_palette::alarmBg();
        const QColor fg = low ? run_palette::lowFg() : run_palette::alarmFg();
        eventItem->setBackground(bg);
        eventItem->setForeground(fg);
        stateItem->setBackground(bg);
        stateItem->setForeground(fg);
        valueItem->setBackground(bg);
        valueItem->setForeground(fg);
    }
    m_table->setItem(row, 0, objectItem);
    m_table->setItem(row, 1, eventItem);
    m_table->setItem(row, 2, stateItem);
    m_table->setItem(row, 3, valueItem);
}
