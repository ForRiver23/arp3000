#include "arp/history/history_window.h"

#include "arp/history/event_page.h"
#include "arp/history/point_tree.h"
#include "arp/history/sample_page.h"
#include "arp/ui/metrics.h"

#include <QTabWidget>
#include <QVBoxLayout>

namespace arp {
namespace history {

HistoryWindow::HistoryWindow(QWidget *parent)
    : QWidget(parent), m_tabs(nullptr), m_samples(nullptr), m_events(nullptr), m_trend(nullptr) {
    setObjectName(QStringLiteral("history.window"));
    const int gap = ui::Metrics::gap();
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(gap * 2, gap * 2, gap * 2, gap * 2);
    m_tabs = new QTabWidget(this);
    m_tabs->setObjectName(QStringLiteral("history.tabs"));
    m_samples = new SamplePage(m_tabs);
    m_events = new EventPage(m_tabs);
    m_tabs->addTab(m_samples, tr("采样值"));
    m_tabs->addTab(m_events, tr("事件"));
    layout->addWidget(m_tabs);
    const QFontMetrics metrics(font());
    const int chars = metrics.averageCharWidth();
    const int line = metrics.height();
    // 最小目标屏幕（1920x1080 缩放 150%，逻辑 1280x720）上含窗口边框也能完整放下。
    resize(qBound(960, chars * 116, 1180), qBound(580, line * 26, 650));
    connect(m_samples, &SamplePage::curveRequested, this, &HistoryWindow::curveRequested);
    connect(m_events, &EventPage::locateRequested, this, &HistoryWindow::locateRequested);
}

void HistoryWindow::setDatabase(db::Database *db) {
    m_samples->setDatabase(db);
    m_events->setDatabase(db);
}

SamplePage *HistoryWindow::samplePage() const { return m_samples; }

EventPage *HistoryWindow::eventPage() const { return m_events; }

void HistoryWindow::setTrendWidget(QWidget *trendWidget) {
    if (m_trend == trendWidget) {
        return;
    }
    if (m_trend != nullptr) {
        const int idx = m_tabs->indexOf(m_trend);
        if (idx >= 0) {
            m_tabs->removeTab(idx);
        }
    }
    m_trend = trendWidget;
    if (m_trend != nullptr) {
        m_tabs->addTab(m_trend, tr("曲线查询"));
    }
}

QWidget *HistoryWindow::trendWidget() const { return m_trend; }

void HistoryWindow::showTrendTab() {
    if (m_trend != nullptr) {
        m_tabs->setCurrentWidget(m_trend);
    }
}

QTabWidget *HistoryWindow::tabWidget() const { return m_tabs; }

void HistoryWindow::showEvents(const QList<EventCategory> &categories, EventLevel level) {
    m_tabs->setCurrentWidget(m_events);
    const QDate today = QDate::currentDate();
    m_events->setRange(QDateTime(today, QTime(0, 0)), QDateTime(today.addDays(1), QTime(0, 0)));
    m_events->setCategories(categories);
    m_events->setLevel(level);
    QString error;
    m_events->runQuery(&error);
}

void HistoryWindow::showSamples(const QList<qint64> &registrationIds, const QDateTime &from,
                                const QDateTime &to, Granularity granularity) {
    m_tabs->setCurrentWidget(m_samples);
    PointTree *tree = m_samples->pointTree();
    const QList<qint64> before = tree->checkedIds();
    for (int i = 0; i < before.size(); ++i) {
        tree->setChecked(before.at(i), false);
    }
    for (int i = 0; i < registrationIds.size(); ++i) {
        tree->setChecked(registrationIds.at(i), true);
    }
    m_samples->setRange(from, to);
    m_samples->setGranularity(granularity);
    // 后台查，窗口先切过来，查完表格自己更新。
    QString error;
    m_samples->startQuery(&error);
}

}  // namespace history
}  // namespace arp
