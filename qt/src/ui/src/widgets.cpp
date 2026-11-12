#include "arp/ui/widgets.h"

#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"
#include "arp/ui/status_tone.h"

#include <QAbstractItemView>
#include <QBoxLayout>
#include <QColor>
#include <QCoreApplication>
#include <QFont>
#include <QHeaderView>
#include <QMessageBox>
#include <QPainter>
#include <QPalette>
#include <QRadialGradient>
#include <QResizeEvent>
#include <QTimerEvent>

namespace arp {
namespace ui {

DataTable::DataTable(QWidget *parent)
    : QTableView(parent)
{
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setSelectionBehavior(QAbstractItemView::SelectRows);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setAlternatingRowColors(true);
    setWordWrap(false);
    verticalHeader()->setVisible(false);
    verticalHeader()->setDefaultSectionSize(Metrics::rowHeight(fontMetrics()));
}

CommandButton::CommandButton(const QString &text, CommandRole role, QWidget *parent)
    : QPushButton(text, parent),
      m_role(role)
{
    QPalette palette = this->palette();
    QFont boldFont = font();
    switch (role) {
    case CommandRole::Primary:
        palette.setColor(QPalette::Button, Palette::accent());
        palette.setColor(QPalette::ButtonText, QColor(255, 255, 255));
        boldFont.setBold(true);
        break;
    case CommandRole::Secondary:
        palette.setColor(QPalette::ButtonText, QColor(158, 195, 230));
        boldFont.setBold(true);
        break;
    case CommandRole::Cancel:
        palette.setColor(QPalette::Button, QColor(58, 47, 31));
        palette.setColor(QPalette::ButtonText, QColor(255, 210, 122));
        break;
    }
    setPalette(palette);
    setFont(boldFont);
}

CommandRole CommandButton::commandRole() const
{
    return m_role;
}

StatusLabel::StatusLabel(const QString &text, QWidget *parent)
    : QLabel(text, parent),
      m_tone(StatusTone::Normal)
{
    setAutoFillBackground(true);
}

void StatusLabel::setTone(StatusTone tone, bool unrestored)
{
    m_tone = tone;
    QPalette palette = this->palette();
    palette.setColor(QPalette::Window, StatusColors::background(tone, unrestored));
    palette.setColor(QPalette::WindowText, StatusColors::foreground(tone, unrestored));
    setPalette(palette);
}

WrapLabel::WrapLabel(const QString &text, QWidget *parent)
    : QLabel(text, parent)
{
    setWordWrap(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
}

void WrapLabel::resizeEvent(QResizeEvent *event)
{
    QLabel::resizeEvent(event);
    fitHeight();
}

void WrapLabel::changeEvent(QEvent *event)
{
    QLabel::changeEvent(event);
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange) {
        fitHeight();
    }
}

void WrapLabel::fitHeight()
{
    // 文字改了也要跟着变：setText 会触发重新布局和 resize，从而回到这里。
    const int needed = heightForWidth(qMax(1, width()));
    if (needed > 0 && needed != minimumHeight()) {
        setMinimumHeight(needed);
    }
}

StatusTone StatusLabel::tone() const
{
    return m_tone;
}

Panel::Panel(const QString &caption, QWidget *parent)
    : QFrame(parent),
      m_body(nullptr)
{
    setFrameShape(QFrame::StyledPanel);
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(Metrics::gap(), Metrics::gap(), Metrics::gap(), Metrics::gap());
    root->setSpacing(Metrics::gap());
    QLabel *title = new QLabel(caption, this);
    QFont titleFont = title->font();
    titleFont.setBold(true);
    title->setFont(titleFont);
    root->addWidget(title);
    m_body = new QVBoxLayout;
    m_body->setSpacing(Metrics::gap());
    root->addLayout(m_body);
}

QVBoxLayout *Panel::bodyLayout() const
{
    return m_body;
}

namespace {

const int kBlinkHalfPeriodMs = 500;

} // namespace

StatusLamp::StatusLamp(QWidget *parent)
    : QWidget(parent),
      m_tone(StatusTone::Normal),
      m_unrestored(true),
      m_blinking(false),
      m_lit(true)
{
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

void StatusLamp::setTone(StatusTone tone, bool unrestored)
{
    if (m_tone == tone && m_unrestored == unrestored) {
        return;
    }
    m_tone = tone;
    m_unrestored = unrestored;
    update();
}

StatusTone StatusLamp::tone() const
{
    return m_tone;
}

QColor StatusLamp::color() const
{
    return StatusColors::lamp(m_tone, m_unrestored);
}

void StatusLamp::setBlinking(bool blinking)
{
    if (m_blinking == blinking) {
        return;
    }
    m_blinking = blinking;
    m_lit = true;
    if (blinking) {
        m_timer.start(kBlinkHalfPeriodMs, this);
    } else {
        m_timer.stop();
    }
    update();
}

bool StatusLamp::isBlinking() const
{
    return m_blinking;
}

bool StatusLamp::isLit() const
{
    return !m_blinking || m_lit;
}

int StatusLamp::diameterFor(const QFontMetrics &metrics)
{
    return qMax(6, metrics.height() * 3 / 5);
}

QSize StatusLamp::sizeHint() const
{
    // 外圈留出光晕的位置。
    const int side = diameterFor(fontMetrics()) + 4;
    return QSize(side, side);
}

QSize StatusLamp::minimumSizeHint() const
{
    return sizeHint();
}

void StatusLamp::paintLamp(QPainter *painter, const QRectF &rect, const QColor &color, bool lit)
{
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    const qreal radius = qMin(rect.width(), rect.height()) / 2.0;
    const QPointF center = rect.center();
    if (lit) {
        QColor halo = color;
        halo.setAlpha(70);
        painter->setPen(Qt::NoPen);
        painter->setBrush(halo);
        painter->drawEllipse(center, radius + 1.5, radius + 1.5);
    }
    // 暗相仍看得出灯的轮廓和颜色，只是不亮。
    const QColor core = lit ? color : color.darker(190);
    QRadialGradient fill(center - QPointF(radius * 0.35, radius * 0.35), radius * 1.4);
    fill.setColorAt(0.0, lit ? core.lighter(145) : core.lighter(115));
    fill.setColorAt(1.0, core);
    painter->setPen(QPen(core.darker(170), 1.0));
    painter->setBrush(fill);
    painter->drawEllipse(center, radius - 0.5, radius - 0.5);
    painter->restore();
}

void StatusLamp::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    const int diameter = diameterFor(fontMetrics());
    const QRectF lamp((width() - diameter) / 2.0, (height() - diameter) / 2.0, diameter, diameter);
    paintLamp(&painter, lamp, color(), isLit());
}

void StatusLamp::timerEvent(QTimerEvent *event)
{
    if (event->timerId() != m_timer.timerId()) {
        QWidget::timerEvent(event);
        return;
    }
    m_lit = !m_lit;
    update();
}

void Notice::warning(QWidget *parent, const QString &title, const QString &text)
{
    QMessageBox box(parent);
    box.setIcon(QMessageBox::Warning);
    box.setWindowTitle(title);
    box.setText(text);
    box.addButton(QCoreApplication::translate("arp::ui::Notice", "确定"), QMessageBox::AcceptRole);
    box.exec();
}

void Notice::information(QWidget *parent, const QString &title, const QString &text)
{
    QMessageBox box(parent);
    box.setIcon(QMessageBox::Information);
    box.setWindowTitle(title);
    box.setText(text);
    box.addButton(QCoreApplication::translate("arp::ui::Notice", "确定"), QMessageBox::AcceptRole);
    box.exec();
}

} // namespace ui
} // namespace arp
