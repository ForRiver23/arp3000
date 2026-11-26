#include "alarm_window.h"

#include "alarm_sound.h"

#include "arp/ui/csv_text.h"
#include "arp/ui/icons.h"
#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/tool_bar.h"
#include "arp/ui/widgets.h"

#include <QAbstractItemView>
#include <QAction>
#include <QBoxLayout>
#include <QFile>
#include <QFileDialog>
#include <QFontMetrics>
#include <QFrame>
#include <QHeaderView>
#include <QKeySequence>
#include <QLabel>
#include <QPageLayout>
#include <QPainter>
#include <QPalette>
#include <QPen>
#include <QPrintPreviewDialog>
#include <QPrinter>
#include <QTableView>
#include <QTextDocument>
#include <QTextStream>

namespace arp {
namespace client {

AlarmCategoryTab::AlarmCategoryTab(AlarmCategory category, QWidget *parent)
    : QAbstractButton(parent), m_category(category), m_alarming(false), m_lampLit(true) {
    setCheckable(true);
    setAttribute(Qt::WA_Hover, true);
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

void AlarmCategoryTab::setLampLit(bool lit) {
    if (m_lampLit != lit) {
        m_lampLit = lit;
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
    const bool checked = isChecked();
    const bool hovered = !checked && underMouse();
    const QPalette &pal = palette();

    // 建筑工程平底底栏页签：选中纯白平底 + 顶部 2px 钴蓝强调条与表格相连，未选中浅石板底。
    const QColor bg = checked ? pal.color(QPalette::Base)
                              : (hovered ? QColor(242, 245, 250) : pal.color(QPalette::Midlight));
    painter.fillRect(r, bg);
    painter.setPen(pal.color(QPalette::Mid));
    if (x() == 0) {
        painter.drawLine(r.topLeft(), r.bottomLeft());
    }
    painter.drawLine(r.topRight(), r.bottomRight());
    painter.drawLine(r.bottomLeft(), r.bottomRight());
    if (checked) {
        const QColor accent = ui::Palette::isPaper(pal) ? ui::Palette::classicSelection()
                                                        : pal.color(QPalette::Highlight);
        painter.fillRect(QRect(r.left(), r.top(), r.width(), 2), accent);
    } else {
        painter.drawLine(r.topLeft(), r.topRight());
    }

    const qreal lamp = qMax(8.0, fm.height() * 0.56);
    const QRectF lampRect(r.left() + fm.averageCharWidth() * 1.1, r.center().y() - lamp / 2.0 + 0.5,
                          lamp, lamp);
    const QColor lampColor = ui::StatusColors::lamp(m_alarming);
    if (m_alarming && !m_lampLit) {
        painter.setPen(QPen(lampColor, 1.5));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(lampRect);
    } else {
        if (m_alarming) {
            QColor halo = lampColor;
            halo.setAlpha(48);
            painter.setPen(Qt::NoPen);
            painter.setBrush(halo);
            painter.drawEllipse(lampRect.adjusted(-2.5, -2.5, 2.5, 2.5));
        }
        painter.setPen(Qt::NoPen);
        painter.setBrush(lampColor);
        painter.drawEllipse(lampRect);
    }

    QFont labelFont = font();
    labelFont.setBold(checked);
    painter.setFont(labelFont);
    painter.setPen(checked ? pal.color(QPalette::Text) : pal.color(QPalette::ButtonText));
    const int textLeft = qRound(lampRect.right()) + ui::Metrics::gap();
    painter.drawText(QRect(textLeft, r.top(), qMax(0, r.right() - textLeft - 2), r.height()),
                     Qt::AlignCenter, text());
}

AlarmWindow::AlarmWindow(QWidget *parent)
    : QWidget(parent),
      m_model(new AlarmModel(this)),
      m_table(new QTableView(this)),
      m_summary(new QLabel(this)),
      m_pause(nullptr)
{
    setObjectName(QStringLiteral("alarm.window"));

    // 工具栏：确定所有、暂停、保存、打印、历史查询、设置、隐藏、打开排序，右侧确认计数。
    // 告警框按 NS3000 的样子图标旁带字（alarm-window.md 第 2 节），其余同统一工具条。
    ui::ToolBar *bar = new ui::ToolBar(tr("告警框"), QStringLiteral("alarm.toolbar"), this);
    bar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    bar->setMovable(false);
    bar->setContentsMargins(0, 0, 0, 0);
    QAction *ackAll = addTool(bar, ui::IconKind::AcknowledgeAll, tr("确定所有"), tr("确认当前分类下全部未确认告警"));
    m_pause = addTool(bar, ui::IconKind::Pause, tr("暂停"), tr("冻结列表，新告警只计数；再按一次继续"));
    m_pause->setCheckable(true);
    QAction *save = addTool(bar, ui::IconKind::Save, tr("保存"), tr("把当前列表导出为 CSV"));
    save->setShortcut(QKeySequence::Save);
    save->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    QAction *print =
        addTool(bar, ui::IconKind::Print, tr("打印"), tr("打印当前分类的告警列表（先预览）"));
    QAction *history =
        addTool(bar, ui::IconKind::History, tr("历史查询"), tr("查当前分类以前的事件（今天起）"));
    history->setObjectName(QStringLiteral("alarm.history"));
    QAction *settings =
        addTool(bar, ui::IconKind::Settings, tr("设置"), tr("各级告警的响声、次数和自动弹出"));
    print->setObjectName(QStringLiteral("alarm.print"));
    settings->setObjectName(QStringLiteral("alarm.settings"));
    QAction *hide = addTool(bar, ui::IconKind::Hide, tr("隐藏"), tr("隐藏告警框，告警继续累计"));
    hide->setShortcut(QKeySequence(Qt::Key_Escape));
    hide->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    QAction *sort = addTool(bar, ui::IconKind::Sort, tr("打开排序"), tr("点击表头排序；关闭时按时间倒序"));
    sort->setCheckable(true);
    // 确认计数放在工具栏外、靠右，窗口窄时也不会被挤进工具栏的溢出菜单。
    m_summary->setObjectName(QStringLiteral("alarm.summary"));
    QFont summaryFont = m_summary->font();
    summaryFont.setBold(true);
    m_summary->setFont(summaryFont);
    m_summary->setContentsMargins(ui::Metrics::gap() * 2, 0, ui::Metrics::gap(), 0);
    QWidget *top = new QWidget(this);
    QHBoxLayout *topLayout = new QHBoxLayout(top);
    topLayout->setContentsMargins(0, 0, 0, 0);
    topLayout->setSpacing(fontMetrics().averageCharWidth() / 2);
    topLayout->addWidget(bar);
    topLayout->addStretch(1);
    topLayout->addWidget(m_summary);

    connect(ackAll, &QAction::triggered, this, &AlarmWindow::onAckAll);
    connect(m_pause, &QAction::toggled, this, &AlarmWindow::onPauseToggled);
    connect(save, &QAction::triggered, this, &AlarmWindow::onSave);
    connect(print, &QAction::triggered, this, &AlarmWindow::onPrint);
    connect(settings, &QAction::triggered, this, &AlarmWindow::settingsRequested);
    connect(history, &QAction::triggered, this,
            [this]() { emit historyRequested(m_model->filter()); });
    connect(hide, &QAction::triggered, this, &QWidget::hide);
    connect(sort, &QAction::toggled, this, &AlarmWindow::onSortToggled);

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
    root->addWidget(top);
    QFrame *topLine = new QFrame(this);
    topLine->setFrameShape(QFrame::HLine);
    topLine->setFrameShadow(QFrame::Plain);
    QPalette linePalette = topLine->palette();
    linePalette.setColor(QPalette::WindowText, linePalette.color(QPalette::Mid));
    topLine->setPalette(linePalette);
    root->addWidget(topLine);
    root->addWidget(m_table, 1);
    root->addWidget(tabs);

    connect(m_model, &AlarmModel::countsChanged, this, &AlarmWindow::refreshCounts);
    loadSampleAlarms();
    refreshCounts();
}

QAction *AlarmWindow::addTool(ui::ToolBar *bar, ui::IconKind icon, const QString &text, const QString &tip)
{
    QAction *action = new QAction(text, this);
    action->setToolTip(tip);
    bar->addCommand(action, icon);
    return action;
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
    const QString site = tr("示例光伏电站");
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
        {-3000, "HMI-1", QT_TR_NOOP("操作员站(1)与服务器(A)通讯中断"), AlarmCategory::SystemComm,
         false},
        {-3000, "HMI-2", QT_TR_NOOP("操作员站(2)与服务器(A)通讯中断"), AlarmCategory::SystemComm,
         false},
        {-3000, "SRV-B", QT_TR_NOOP("服务器(B)与服务器(A)通讯中断"), AlarmCategory::SystemComm,
         false},
        {-2500, "503", QT_TR_NOOP("#1 光伏集电线 503 断路器 事故跳闸"), AlarmCategory::Accident,
         false},
        {-2000, "503", QT_TR_NOOP("#1 光伏集电线 503 断路器 合→分"), AlarmCategory::Cos, false},
        {-1999, "503", QT_TR_NOOP("#1 光伏集电线 503 断路器 分闸 SOE"), AlarmCategory::Soe, true},
        {-1000, "35kV I 母", QT_TR_NOOP("35kV I 母 Uab 越上限 38.60kV"), AlarmCategory::OverLimit,
         false},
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

void AlarmWindow::setAckHandler(
    const std::function<QList<qint64>(const QList<qint64> &, QString *)> &handler)
{
    m_ackHandler = handler;
}

void AlarmWindow::onAckAll()
{
    QList<qint64> ids;
    int accidents = 0;
    const QList<AlarmEvent> events = m_model->visibleEvents();
    for (int i = 0; i < events.size(); ++i) {
        if (!events.at(i).acked) {
            ids.append(events.at(i).id);
            accidents += events.at(i).category == AlarmCategory::Accident ? 1 : 0;
        }
    }
    if (ids.isEmpty()) {
        return;
    }
    // 事故告警一确认就停长鸣、停闪：一并确认前先问一声（缺省取消），免得还没看清是哪条事故。
    if (accidents > 0 && isVisible() && !testAttribute(Qt::WA_DontShowOnScreen) &&
        !ui::Notice::confirmAction(this, tr("确定所有"),
                                   tr("要确认的 %1 条告警里有 %2 条事故告警。确定全部确认？")
                                       .arg(ids.size())
                                       .arg(accidents),
                                   tr("全部确认"))) {
        return;
    }
    acknowledge(ids);
}

/* 先交给确认的去向（核对登录、写确认队列），写成了的才在模型里标为已确认。 */
void AlarmWindow::acknowledge(const QList<qint64> &ids)
{
    QList<qint64> done = ids;
    if (m_ackHandler) {
        QString error;
        done = m_ackHandler(ids, &error);
    }
    m_model->ackIds(done);
    if (!done.isEmpty()) {
        emit ackRequested(done);
    }
}

void AlarmWindow::onPauseToggled(bool paused)
{
    m_pause->setText(paused ? tr("继续") : tr("暂停"));
    m_pause->setIcon(ui::Icons::icon(paused ? ui::IconKind::Preview : ui::IconKind::Pause));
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
        ui::Notice::warning(this, tr("保存告警列表"), tr("无法写入文件：%1").arg(out.errorString()));
        return;
    }
    QTextStream stream(&out);
    stream.setCodec("UTF-8");
    stream << ui::csvLine(QStringList() << tr("状态") << tr("时间") << tr("厂站名")
                                        << tr("间隔名") << tr("信息") << tr("类别"))
           << '\n';
    const QList<AlarmEvent> events = m_model->visibleEvents();
    for (int i = 0; i < events.size(); ++i) {
        const AlarmEvent &e = events.at(i);
        stream << ui::csvLine(QStringList() << (e.acked ? tr("已确认") : tr("未确认"))
                                            << AlarmModel::timeText(e.time) << e.siteName
                                            << e.bayName << e.text << alarmCategoryKind(e.category))
               << '\n';
    }
    stream.flush();
    if (stream.status() != QTextStream::Ok) {
        ui::Notice::warning(this, tr("保存告警列表"), tr("写入文件失败：%1").arg(out.errorString()));
    }
}

/* 打印的内容是一张表，按纸面排：标题写当前分类和打印时间，未确认的行加粗。 */
QString AlarmWindow::printHtml() const {
    QString html =
        QStringLiteral(
            "<html><body><h3>%1</h3><p>%2</p>"
            "<table border=\"1\" cellspacing=\"0\" cellpadding=\"3\" width=\"100%\"><tr>")
            .arg(tr("告警列表（%1）").arg(alarmCategoryTitle(m_model->filter())).toHtmlEscaped(),
                 tr("打印时间 %1")
                     .arg(QDateTime::currentDateTime().toString(
                         QStringLiteral("yyyy-MM-dd HH:mm:ss"))));
    const QStringList headers = QStringList() << tr("状态") << tr("时间") << tr("厂站名")
                                              << tr("间隔名") << tr("信息") << tr("类别");
    for (int i = 0; i < headers.size(); ++i) {
        html += QStringLiteral("<th>%1</th>").arg(headers.at(i).toHtmlEscaped());
    }
    html += QStringLiteral("</tr>");
    const QList<AlarmEvent> events = m_model->visibleEvents();
    for (int i = 0; i < events.size(); ++i) {
        const AlarmEvent &e = events.at(i);
        const QStringList cells =
            QStringList() << (e.acked ? tr("已确认") : tr("未确认")) << AlarmModel::timeText(e.time)
                          << e.siteName << e.bayName << e.text << alarmCategoryKind(e.category);
        html += QStringLiteral("<tr>");
        for (int c = 0; c < cells.size(); ++c) {
            const QString cell = cells.at(c).toHtmlEscaped();
            html += e.acked ? QStringLiteral("<td>%1</td>").arg(cell)
                            : QStringLiteral("<td><b>%1</b></td>").arg(cell);
        }
        html += QStringLiteral("</tr>");
    }
    html += QStringLiteral("</table></body></html>");
    return html;
}

void AlarmWindow::printTo(QPrinter *printer) const {
    QTextDocument document;
    document.setDefaultFont(font());
    document.setHtml(printHtml());
    document.print(printer);
}

void AlarmWindow::onPrint() {
    QPrinter printer(QPrinter::HighResolution);
    printer.setPageOrientation(QPageLayout::Landscape);
    QPrintPreviewDialog preview(&printer, this);
    preview.setWindowTitle(tr("打印告警列表"));
    connect(&preview, &QPrintPreviewDialog::paintRequested, this,
            [this](QPrinter *target) { printTo(target); });
    preview.exec();
}

void AlarmWindow::setFlashPhase(bool on) {
    bool anyFlashing = false;
    for (int i = 0; i < m_tabs.size(); ++i) {
        const AlarmCategory category = m_tabs.at(i)->category();
        if (flashes(category) && m_model->unackedCount(category) > 0) {
            anyFlashing = true;
        }
    }
    for (int i = 0; i < m_tabs.size(); ++i) {
        const AlarmCategory category = m_tabs.at(i)->category();
        const bool flashing = category == AlarmCategory::Overview
                                  ? anyFlashing
                                  : flashes(category) && m_model->unackedCount(category) > 0;
        m_tabs.at(i)->setLampLit(on || !flashing);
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
    acknowledge(QList<qint64>() << events.at(index.row()).id);
}

void AlarmWindow::refreshCounts()
{
    const AlarmCategory current = m_model->filter();
    const int unacked = m_model->unackedCount(current);
    const int acked = m_model->ackedCount(current);
    const QString counts = tr("未确认：%1  已确认：%2").arg(unacked).arg(acked);
    m_summary->setText(counts);
    QPalette summaryPalette = palette();
    summaryPalette.setColor(
        QPalette::WindowText,
        unacked > 0 ? ui::StatusColors::foreground(summaryPalette, ui::StatusTone::Alarm, true)
                    : summaryPalette.color(QPalette::PlaceholderText));
    m_summary->setPalette(summaryPalette);
    setWindowTitle(tr("告警框  %1-%2").arg(alarmCategoryTitle(current)).arg(counts));
    for (int i = 0; i < m_tabs.size(); ++i) {
        m_tabs.at(i)->setAlarming(m_model->unackedCount(m_tabs.at(i)->category()) > 0);
    }
}

} // namespace client
} // namespace arp
