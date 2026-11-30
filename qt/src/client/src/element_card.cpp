#include "element_card.h"

#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/symbol_colors.h"

#include <QFont>
#include <QGridLayout>
#include <QLabel>
#include <QPainter>
#include <QPalette>
#include <QStringList>
#include <QStyle>
#include <QStyleOption>
#include <QVBoxLayout>

namespace arp {
namespace client {

namespace {

const char kTimeFormat[] = "yyyy-MM-dd HH:mm:ss";

/* 分隔线：浅灰细线（纸面的中灰），不抢字的眼。 */
QFrame *separator(QWidget *parent) {
    QFrame *line = new QFrame(parent);
    line->setFrameShape(QFrame::HLine);
    line->setFrameShadow(QFrame::Plain);
    QPalette palette = line->palette();
    palette.setColor(QPalette::WindowText, palette.color(QPalette::Mid));
    line->setPalette(palette);
    return line;
}

/* 列名、厂站间隔这些次要文字：纸面的次要字色。 */
QColor secondary(const QWidget *widget) {
    return widget->palette().color(QPalette::PlaceholderText);
}

void tint(QLabel *label, const QColor &color) {
    QPalette palette = label->palette();
    palette.setColor(QPalette::WindowText, color);
    label->setPalette(palette);
}

}  // namespace

ElementCard::ElementCard(QWidget *parent)
    : QFrame(parent),
      m_accentLevel(0),
      m_title(nullptr),
      m_place(nullptr),
      m_state(nullptr),
      m_signalBox(nullptr),
      m_signalGrid(nullptr),
      m_alarmBox(nullptr),
      m_alarmList(nullptr),
      m_signBox(nullptr),
      m_signList(nullptr) {
    setObjectName(QStringLiteral("sld.card"));
    // 浮在画面上、不抢焦点、不进任务栏。
    setWindowFlags(Qt::ToolTip | Qt::FramelessWindowHint);
    setAttribute(Qt::WA_ShowWithoutActivating, true);
    // 同程序里的悬停提示：纸面调色板，白底黑字、柔和细框加顶部状态色条（paintEvent）。
    // 不设前景角色：子控件会跟着继承，标签、分隔线就不认各自设的字色了。
    setPalette(arp::ui::Palette::paperPalette());
    setFrameShape(QFrame::NoFrame);

    const int gap = arp::ui::Metrics::gap();
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(gap * 3, gap * 3 + 2, gap * 3, gap * 3);
    root->setSpacing(gap + gap / 2);
    m_title = new QLabel(this);
    m_title->setObjectName(QStringLiteral("sld.card.title"));
    QFont titleFont = m_title->font();
    titleFont.setBold(true);
    titleFont.setPointSize(titleFont.pointSize() + 2);
    m_title->setFont(titleFont);
    m_place = new QLabel(this);
    tint(m_place, secondary(this));
    m_state = new QLabel(this);
    m_signalBox = new QWidget(this);
    m_signalGrid = new QGridLayout(m_signalBox);
    m_signalGrid->setContentsMargins(0, 0, 0, 0);
    m_signalGrid->setHorizontalSpacing(gap * 4);
    m_signalGrid->setVerticalSpacing(gap);
    m_alarmBox = new QWidget(this);
    m_alarmList = new QVBoxLayout(m_alarmBox);
    m_alarmList->setContentsMargins(0, 0, 0, 0);
    m_alarmList->setSpacing(gap);
    m_signBox = new QWidget(this);
    m_signBox->setObjectName(QStringLiteral("sld.card.signs"));
    m_signList = new QVBoxLayout(m_signBox);
    m_signList->setContentsMargins(0, 0, 0, 0);
    m_signList->setSpacing(gap);
    root->addWidget(m_title);
    root->addWidget(m_place);
    root->addWidget(m_state);
    root->addWidget(m_signBox);
    root->addWidget(separator(this));
    root->addWidget(m_signalBox);
    root->addWidget(separator(this));
    root->addWidget(m_alarmBox);
}

QLabel *ElementCard::addLabel(const QString &text, QWidget *parent) {
    QLabel *label = new QLabel(text, parent);
    m_rows.append(label);
    return label;
}

void ElementCard::clearRows() {
    for (int i = 0; i < m_rows.size(); ++i) {
        delete m_rows.at(i);
    }
    m_rows.clear();
}

void ElementCard::setInfo(const arp::canvas::ElementInfo &info) {
    m_elementId = info.elementId;
    m_title->setText(info.name);
    QStringList place;
    if (!info.site.isEmpty()) {
        place << info.site;
    }
    if (!info.bay.isEmpty()) {
        place << info.bay;
    }
    m_place->setText(place.isEmpty() ? tr("厂站、间隔未登记") : place.join(QStringLiteral("  ")));
    QStringList state;
    if (!info.position.isEmpty()) {
        state << tr("位置：%1").arg(info.position);
    }
    if (!info.signs.isEmpty()) {
        state << tr("挂牌：%1 块").arg(info.signs.size());
    } else {
        state << (info.tagged ? (info.tagText.isEmpty() ? tr("挂牌：已挂牌")
                                                        : tr("挂牌：%1").arg(info.tagText))
                              : tr("挂牌：无"));
    }
    if (!info.manualNote.isEmpty()) {
        state << info.manualNote;
    }
    m_state->setText(state.join(QStringLiteral("    ")));
    clearRows();
    m_accentLevel = 0;
    for (int i = 0; i < info.alarms.size(); ++i) {
        m_accentLevel = qMax(m_accentLevel, info.alarms.at(i).accident ? 2 : 1);
    }
    fillSigns(info);
    fillSignals(info);
    fillAlarms(info);
    adjustSize();
    update();
}

/* 关联信号一行一个：关联、信号、当前值、品质、时标；品质不正常时用「通讯中断」的状态色。 */
void ElementCard::fillSignals(const arp::canvas::ElementInfo &info) {
    const QStringList headers = QStringList() << tr("关联") << tr("信号") << tr("当前值")
                                              << tr("品质") << tr("时标");
    for (int c = 0; c < headers.size(); ++c) {
        QLabel *head = addLabel(headers.at(c), m_signalBox);
        QFont headFont = head->font();
        headFont.setBold(true);
        head->setFont(headFont);
        tint(head, secondary(this));
        m_signalGrid->addWidget(head, 0, c);
    }
    for (int i = 0; i < info.lines.size(); ++i) {
        const arp::canvas::ElementSignalInfo &line = info.lines.at(i);
        const bool reading = line.hasReading;
        const QString quality = reading ? arp::canvas::qualityText(line) : QString();
        const QString cells[] = {line.role, line.name, reading ? line.value : QStringLiteral("--"),
                                 reading ? quality : QStringLiteral("--"),
                                 reading && line.time.isValid()
                                     ? line.time.toString(QLatin1String(kTimeFormat))
                                     : QStringLiteral("--")};
        for (int c = 0; c < 5; ++c) {
            QLabel *cell = addLabel(cells[c], m_signalBox);
            if (c == 2 && reading) {
                QFont valueFont = cell->font();
                valueFont.setBold(true);
                cell->setFont(valueFont);
            }
            if (c == 3 && reading && line.manual != 0) {
                tint(cell, line.manual == 2 ? arp::ui::SymbolColors::manualBlocked()
                                            : arp::ui::SymbolColors::manualSet());
            } else if (c == 3 && reading && line.credibility != arp::canvas::Credibility::Normal) {
                tint(cell, arp::ui::StatusColors::foreground(palette(),
                                                             arp::ui::StatusTone::CommBreak, true));
            }
            m_signalGrid->addWidget(cell, i + 1, c);
        }
    }
}

/* 这个设备的未确认告警：级别、时间、信息；事故用告警色，其余用次级告警色。 */
void ElementCard::fillAlarms(const arp::canvas::ElementInfo &info) {
    if (info.alarms.isEmpty()) {
        QLabel *none = addLabel(tr("未确认告警：无"), m_alarmBox);
        tint(none, secondary(this));
        m_alarmList->addWidget(none);
        return;
    }
    QLabel *count = addLabel(tr("未确认告警 %1 条").arg(info.alarms.size()), m_alarmBox);
    QFont countFont = count->font();
    countFont.setBold(true);
    count->setFont(countFont);
    m_alarmList->addWidget(count);
    for (int i = 0; i < info.alarms.size(); ++i) {
        const arp::canvas::ElementAlarmInfo &alarm = info.alarms.at(i);
        QLabel *row = addLabel(
            tr("%1  %2  %3")
                .arg(alarm.level, alarm.time.toString(QLatin1String(kTimeFormat)), alarm.text),
            m_alarmBox);
        tint(row, arp::ui::StatusColors::foreground(
                      palette(),
                      alarm.accident ? arp::ui::StatusTone::Alarm : arp::ui::StatusTone::LowAlarm,
                      true));
        m_alarmList->addWidget(row);
    }
}

/* 这个设备在挂的安全标示牌，一块一行：名称、闭锁语义、挂牌人、挂牌时间；闭锁类用告警色写名称。
 * 没有在挂牌时这一栏不占地方。 */
void ElementCard::fillSigns(const arp::canvas::ElementInfo &info) {
    m_signBox->setVisible(!info.signs.isEmpty());
    for (int i = 0; i < info.signs.size(); ++i) {
        const arp::canvas::ElementSignInfo &sign = info.signs.at(i);
        const QString time = sign.CREATETIME.isValid()
                                 ? sign.CREATETIME.toString(QLatin1String(kTimeFormat))
                                 : tr("时间未记");
        const QString person =
            sign.CREATEPERSON.trimmed().isEmpty() ? tr("未记名") : sign.CREATEPERSON.trimmed();
        QLabel *row = addLabel(tr("【%1】%2  %3  挂牌人：%4  %5")
                                   .arg(sign.shortText, sign.SIGNNAME, sign.banText, person, time),
                               m_signBox);
        QFont rowFont = row->font();
        rowFont.setBold(sign.blocking);
        row->setFont(rowFont);
        tint(row,
             arp::ui::StatusColors::paperForeground(
                 sign.blocking ? arp::ui::StatusTone::Alarm : arp::ui::StatusTone::LowAlarm, true));
        m_signList->addWidget(row);
    }
}

void ElementCard::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    QPainter painter(this);
    QStyleOptionFrame option;
    option.initFrom(this);
    style()->drawPrimitive(QStyle::PE_PanelTipLabel, &option, &painter, this);
    // 顶部 3px 状态色条：正常钴蓝、一般告警琥珀、事故红，扫一眼即可判断设备是否带未确认告警。
    const QColor stripe = m_accentLevel == 2
                              ? arp::ui::StatusColors::lamp(true)
                              : (m_accentLevel == 1
                                     ? arp::ui::StatusColors::paperForeground(
                                           arp::ui::StatusTone::LowAlarm, true)
                                     : arp::ui::Palette::classicSelection());
    painter.fillRect(QRect(1, 1, qMax(0, width() - 2), 3), stripe);
}

QString ElementCard::plainText() const {
    QStringList lines;
    lines << m_title->text() << m_place->text() << m_state->text();
    for (int i = 0; i < m_rows.size(); ++i) {
        lines << m_rows.at(i)->text();
    }
    return lines.join(QLatin1Char('\n'));
}

}  // namespace client
}  // namespace arp
