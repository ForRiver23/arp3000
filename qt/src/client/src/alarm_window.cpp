#include "alarm_window.h"

#include <QAbstractItemView>
#include <QBoxLayout>
#include <QFile>
#include <QFileDialog>
#include <QFontMetrics>
#include <QFrame>
#include <QHeaderView>
#include <QLabel>
#include <QPainter>
#include <QPalette>
#include <QStyle>
#include <QTableView>
#include <QTextStream>
#include <QToolButton>

namespace arp {
namespace client {

namespace {

// 告警框沿用示例的浅色外观，单独设置调色板，不跟随运行程序的深色调色板（alarm-window.md 第 1 节）。
QPalette alarmPalette()
{
    QPalette p;
    p.setColor(QPalette::Window, QColor(240, 240, 240));
    p.setColor(QPalette::WindowText, QColor(0, 0, 0));
    p.setColor(QPalette::Base, QColor(255, 255, 255));
    p.setColor(QPalette::AlternateBase, QColor(255, 255, 255));
    p.setColor(QPalette::Text, QColor(0, 0, 0));
    p.setColor(QPalette::Button, QColor(240, 240, 240));
    p.setColor(QPalette::ButtonText, QColor(0, 0, 0));
    p.setColor(QPalette::Highlight, QColor(204, 228, 247));
    p.setColor(QPalette::HighlightedText, QColor(0, 0, 0));
    p.setColor(QPalette::Mid, QColor(200, 200, 200));
    return p;
}

const QColor kLampRed(230, 0, 0);
const QColor kLampGreen(0, 200, 0);

} // namespace

AlarmCategoryTab::AlarmCategoryTab(AlarmCategory category, QWidget *parent)
    : QAbstractButton(parent),
      m_category(category),
      m_alarming(false)
{
    setCheckable(true);
    setText(alarmCategoryTitle(category));
    setObjectName(QStringLiteral("alarm.tab.%1").arg(static_cast<int>(category)));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void AlarmCategoryTab::setAlarming(bool alarming)
{
    if (m_alarming != alarming) {
        m_alarming = alarming;
        update();
    }
}

QSize AlarmCategoryTab::sizeHint() const
{
    // 宽高按字体量出：灯 + 间隔 + 文字 + 两侧边距，多分辨率下一致。
    const QFontMetrics fm(font());
    const int lamp = fm.height();
    return QSize(lamp + fm.horizontalAdvance(text()) + fm.averageCharWidth() * 6, fm.height() * 2);
}

void AlarmCategoryTab::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QRect r = rect();
    const QFontMetrics fm(font());
    // 按下的页签凹陷显示；其他页签之间用竖线分隔。
    if (isChecked()) {
        painter.fillRect(r, palette().color(QPalette::Highlight));
    }
    painter.setPen(palette().color(QPalette::Mid));
    painter.drawLine(r.topRight(), r.bottomRight());
    const int lamp = fm.height() * 3 / 4;
    const QRect lampRect(r.left() + fm.averageCharWidth(), r.center().y() - lamp / 2, lamp, lamp);
    painter.setPen(Qt::NoPen);
    painter.setBrush(m_alarming ? kLampRed : kLampGreen);
    painter.drawEllipse(lampRect);
    painter.setPen(palette().color(QPalette::ButtonText));
    painter.drawText(QRect(lampRect.right(), r.top(), r.right() - lampRect.right(), r.height()), Qt::AlignCenter,
                     text());
}

AlarmWindow::AlarmWindow(QWidget *parent)
    : QWidget(parent),
      m_model(new AlarmModel(this)),
      m_table(new QTableView(this)),
      m_summary(new QLabel(this)),
      m_pause(nullptr)
{
    setObjectName(QStringLiteral("alarm.window"));
    setPalette(alarmPalette());
    setAutoFillBackground(true);

    // 工具栏：确定所有、暂停、保存、打印、历史查询、设置、隐藏、打开排序，右侧确认计数。
    QWidget *bar = new QWidget(this);
    bar->setObjectName(QStringLiteral("alarm.toolbar"));
    QHBoxLayout *barLayout = new QHBoxLayout(bar);
    barLayout->setContentsMargins(0, 0, 0, 0);
    barLayout->setSpacing(fontMetrics().averageCharWidth());
    QToolButton *ackAll = addTool(bar, QStyle::SP_DialogApplyButton, tr("确定所有"), tr("确认当前分类下全部未确认告警"));
    m_pause = addTool(bar, QStyle::SP_MediaPause, tr("暂停"), tr("冻结列表，新告警只计数；再按一次继续"));
    m_pause->setCheckable(true);
    QToolButton *save = addTool(bar, QStyle::SP_DialogSaveButton, tr("保存"), tr("把当前列表导出为 CSV"));
    QToolButton *print = addTool(bar, QStyle::SP_FileDialogDetailedView, tr("打印"), tr("待接入"));
    QToolButton *history = addTool(bar, QStyle::SP_FileDialogContentsView, tr("历史查询"), tr("待接入"));
    QToolButton *settings = addTool(bar, QStyle::SP_FileDialogInfoView, tr("设置"), tr("待接入"));
    QToolButton *hide = addTool(bar, QStyle::SP_TitleBarMinButton, tr("隐藏"), tr("隐藏告警框，告警继续累计"));
    QToolButton *sort = addTool(bar, QStyle::SP_ArrowDown, tr("打开排序"), tr("点击表头排序；关闭时按时间倒序"));
    sort->setCheckable(true);
    print->setEnabled(false);
    history->setEnabled(false);
    settings->setEnabled(false);
    m_summary->setObjectName(QStringLiteral("alarm.summary"));
    barLayout->addSpacing(fontMetrics().averageCharWidth() * 3);
    barLayout->addWidget(m_summary);
    barLayout->addStretch(1);

    connect(ackAll, &QToolButton::clicked, this, &AlarmWindow::onAckAll);
    connect(m_pause, &QToolButton::toggled, this, &AlarmWindow::onPauseToggled);
    connect(save, &QToolButton::clicked, this, &AlarmWindow::onSave);
    connect(hide, &QToolButton::clicked, this, &QWidget::hide);
    connect(sort, &QToolButton::toggled, this, &AlarmWindow::onSortToggled);

    // 表格：状态 | 时间 | 厂站名 | 间隔名 | 信息 | 类别；行高、列宽按字体量出。
    m_table->setObjectName(QStringLiteral("alarm.table"));
    m_table->setModel(m_model);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setShowGrid(true);
    m_table->setWordWrap(false);
    m_table->verticalHeader()->setVisible(false);
    m_table->verticalHeader()->setDefaultSectionSize(fontMetrics().height() * 8 / 5);
    QHeaderView *header = m_table->horizontalHeader();
    header->setHighlightSections(false);
    header->setStretchLastSection(true);
    const int ch = fontMetrics().averageCharWidth();
    header->resizeSection(AlarmModel::ColState, fontMetrics().horizontalAdvance(tr("状态")) + ch * 2);
    header->resizeSection(AlarmModel::ColTime, fontMetrics().horizontalAdvance(QStringLiteral("0000-00-00 00:00:00:000")) + ch * 4);
    header->resizeSection(AlarmModel::ColSite, ch * 18);
    header->resizeSection(AlarmModel::ColBay, ch * 12);
    header->resizeSection(AlarmModel::ColText, ch * 48);
    connect(m_table, &QTableView::doubleClicked, this, &AlarmWindow::onRowActivated);

    // 底部分类页签。
    QWidget *tabs = new QWidget(this);
    tabs->setObjectName(QStringLiteral("alarm.tabs"));
    QHBoxLayout *tabLayout = new QHBoxLayout(tabs);
    tabLayout->setContentsMargins(0, 0, 0, 0);
    tabLayout->setSpacing(0);
    for (int i = 0; i < kAlarmCategoryCount; ++i) {
        AlarmCategoryTab *tab = new AlarmCategoryTab(alarmCategoryAt(i), tabs);
        tab->setChecked(i == 0);
        connect(tab, &AlarmCategoryTab::clicked, this, &AlarmWindow::onCategoryClicked);
        tabLayout->addWidget(tab);
        m_tabs.append(tab);
    }

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(ch, ch / 2, ch, ch / 2);
    root->setSpacing(ch / 2);
    root->addWidget(bar);
    root->addWidget(m_table, 1);
    root->addWidget(tabs);

    connect(m_model, &AlarmModel::countsChanged, this, &AlarmWindow::refreshCounts);
    loadSampleAlarms();
    refreshCounts();
}

QToolButton *AlarmWindow::addTool(QWidget *bar, int standardIcon, const QString &text, const QString &tip)
{
    QToolButton *button = new QToolButton(bar);
    button->setIcon(style()->standardIcon(static_cast<QStyle::StandardPixmap>(standardIcon)));
    button->setText(text);
    button->setToolTip(tip);
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    button->setAutoRaise(true);
    bar->layout()->addWidget(button);
    return button;
}

bool AlarmWindow::hasUnrestored() const
{
    return unrestoredCount() > 0;
}

int AlarmWindow::unrestoredCount() const
{
    return m_model->unackedCount(AlarmCategory::Overview);
}

void AlarmWindow::loadSampleAlarms()
{
    // 合成样例，站名、主机名都是虚构的，不对应任何现场站。中文源串写成 tr() 字面量，lupdate 才能抽取。
    const QString site = tr("测试光伏电站");
    const QDateTime base = QDateTime::currentDateTime();
    struct Row {
        qint64 offsetMs;
        const char *bay;
        const char *text;
        AlarmCategory category;
        bool acked;
    };
    const Row rows[] = {
        {-60000 - 127, "SRV-A", QT_TR_NOOP("服务器(A) 成功启动"), AlarmCategory::SystemComm, false},
        {-3000, "HMI-1", QT_TR_NOOP("操作员站(1)与服务器(A)通讯中断"), AlarmCategory::SystemComm, false},
        {-3000, "HMI-2", QT_TR_NOOP("操作员站(2)与服务器(A)通讯中断"), AlarmCategory::SystemComm, false},
        {-3000, "SRV-B", QT_TR_NOOP("服务器(B)与服务器(A)通讯中断"), AlarmCategory::SystemComm, false},
        {-2000, "503", QT_TR_NOOP("#1 光伏集电线 503 断路器 合→分"), AlarmCategory::Cos, false},
        {-1999, "503", QT_TR_NOOP("#1 光伏集电线 503 断路器 分闸 SOE"), AlarmCategory::Soe, true},
        {-1000, "35kV I 母", QT_TR_NOOP("35kV I 母 Uab 越上限 38.60kV"), AlarmCategory::OverLimit, false},
    };
    for (unsigned i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i) {
        AlarmEvent event;
        event.time = base.addMSecs(rows[i].offsetMs);
        event.siteName = site;
        event.bayName = QString::fromUtf8(rows[i].bay);
        event.text = tr(rows[i].text);
        event.category = rows[i].category;
        event.acked = rows[i].acked;
        m_model->addEvent(event);
    }
}

void AlarmWindow::onAckAll()
{
    QList<qint64> ids;
    const QList<AlarmEvent> events = m_model->visibleEvents();
    for (int i = 0; i < events.size(); ++i) {
        if (!events.at(i).acked) {
            ids.append(events.at(i).id);
        }
    }
    m_model->ackAllVisible();
    if (!ids.isEmpty()) {
        emit ackRequested(ids);
    }
}

void AlarmWindow::onPauseToggled(bool paused)
{
    m_pause->setText(paused ? tr("继续") : tr("暂停"));
    m_pause->setIcon(style()->standardIcon(paused ? QStyle::SP_MediaPlay : QStyle::SP_MediaPause));
    m_model->setPaused(paused);
}

void AlarmWindow::onSave()
{
    const QString file = QFileDialog::getSaveFileName(this, tr("保存告警列表"), QString(), tr("CSV 文件 (*.csv)"));
    if (file.isEmpty()) {
        return;
    }
    QFile out(file);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        return;
    }
    QTextStream stream(&out);
    stream.setCodec("UTF-8");
    stream << tr("状态") << ',' << tr("时间") << ',' << tr("厂站名") << ',' << tr("间隔名") << ',' << tr("信息") << ','
           << tr("类别") << '\n';
    const QList<AlarmEvent> events = m_model->visibleEvents();
    for (int i = 0; i < events.size(); ++i) {
        const AlarmEvent &e = events.at(i);
        QString text = e.text;
        text.replace(QLatin1Char('"'), QStringLiteral("\"\""));
        stream << (e.acked ? tr("已确认") : tr("未确认")) << ',' << AlarmModel::timeText(e.time) << ',' << e.siteName
               << ',' << e.bayName << ",\"" << text << "\"," << alarmCategoryKind(e.category) << '\n';
    }
}

void AlarmWindow::onSortToggled(bool on)
{
    m_table->setSortingEnabled(on);
    if (!on) {
        m_model->sort(AlarmModel::ColTime, Qt::DescendingOrder);
    }
}

void AlarmWindow::onCategoryClicked()
{
    AlarmCategoryTab *clicked = qobject_cast<AlarmCategoryTab *>(sender());
    if (clicked == nullptr) {
        return;
    }
    for (int i = 0; i < m_tabs.size(); ++i) {
        m_tabs.at(i)->setChecked(m_tabs.at(i) == clicked);
    }
    m_model->setFilter(clicked->category());
}

void AlarmWindow::onRowActivated(const QModelIndex &index)
{
    if (!index.isValid()) {
        return;
    }
    const QList<AlarmEvent> events = m_model->visibleEvents();
    if (index.row() < 0 || index.row() >= events.size() || events.at(index.row()).acked) {
        return;
    }
    const qint64 id = events.at(index.row()).id;
    m_model->ackRow(index.row());
    emit ackRequested(QList<qint64>() << id);
}

void AlarmWindow::refreshCounts()
{
    const AlarmCategory current = m_model->filter();
    const int unacked = m_model->unackedCount(current);
    const int acked = m_model->ackedCount(current);
    const QString counts = tr(">>>未确认：%1条 已确认：%2条 <<<").arg(unacked).arg(acked);
    m_summary->setText(counts);
    setWindowTitle(tr("告警框  %1-%2").arg(alarmCategoryTitle(current)).arg(counts));
    for (int i = 0; i < m_tabs.size(); ++i) {
        m_tabs.at(i)->setAlarming(m_model->unackedCount(m_tabs.at(i)->category()) > 0);
    }
}

} // namespace client
} // namespace arp
