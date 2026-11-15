#include "arp/proto_page/monitor_record_detail.h"

#include "arp/proto_page/proto_page_ui.h"
#include "arp/ui/status_tone.h"

#include <QFontDatabase>
#include <QFontInfo>
#include <QHeaderView>
#include <QPlainTextEdit>
#include <QResizeEvent>
#include <QScrollBar>
#include <QSplitter>
#include <QStringList>
#include <QTextBlock>
#include <QTextCursor>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

namespace arp {
namespace proto_page {
namespace {

const int kBytesPerLine = 16;
// 每行：4 位偏移和两个空格，再是每字节「XX 」，再空一格写字符。
const int kHexStart = 6;
const int kAsciiStart = kHexStart + kBytesPerLine * 3 + 1;
const int kFieldRole = Qt::UserRole + 1;

/* 原文区要等宽才对得齐：系统给的等宽字体（没有平台主题时可能给回普通字体）不等宽时按等宽族名找。 */
QFont monospaceFont(const QFont &base) {
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    if (!QFontInfo(mono).fixedPitch()) {
        mono = QFont(QStringLiteral("monospace"));
        mono.setStyleHint(QFont::TypeWriter);
        mono.setFixedPitch(true);
    }
    mono.setPointSizeF(base.pointSizeF());
    return mono;
}

}  // namespace

MonitorRecordDetail::MonitorRecordDetail(QWidget *parent)
    : QWidget(parent), m_parser(nullptr), m_highlighted(0) {
    setObjectName(QStringLiteral("MonitorRecordDetail"));
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    m_split = new QSplitter(Qt::Horizontal, this);
    m_split->setObjectName(QStringLiteral("MonitorDetailSplit"));
    m_fields = new QTreeWidget(m_split);
    m_fields->setObjectName(QStringLiteral("MonitorParseTree"));
    m_fields->setColumnCount(2);
    m_fields->setHeaderLabels(QStringList() << tr("解析") << tr("取值"));
    m_fields->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_fields->header()->setStretchLastSection(true);
    m_hex = new QPlainTextEdit(m_split);
    m_hex->setObjectName(QStringLiteral("MonitorHexView"));
    m_hex->setReadOnly(true);
    m_hex->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_hex->setFont(monospaceFont(font()));
    m_split->addWidget(m_fields);
    m_split->addWidget(m_hex);
    m_split->setStretchFactor(0, 1);
    m_split->setStretchFactor(1, 1);
    layout->addWidget(m_split);
    connect(m_fields, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *item) {
        const int index = item == nullptr ? -1 : item->data(0, kFieldRole).toInt();
        if (index >= 0 && index < m_current.size()) {
            highlightBytes(m_current.at(index).offset, m_current.at(index).length);
        } else {
            highlightBytes(-1, 0);
        }
    });
}

void MonitorRecordDetail::setFieldParser(const RecordFieldParser *parser) { m_parser = parser; }

/* 解析树按 level 挂父子；第一层展开。 */
void MonitorRecordDetail::setRecord(const MonitorRecord &record, const QString &portLabel) {
    m_current =
        m_parser != nullptr ? m_parser->parseFields(record) : basicFields(record, portLabel);
    m_fields->clear();
    QList<QTreeWidgetItem *> parents;
    for (int i = 0; i < m_current.size(); ++i) {
        const ParsedField &field = m_current.at(i);
        const int level = qMax(0, qMin(field.level, parents.size()));
        while (parents.size() > level) {
            parents.removeLast();
        }
        QTreeWidgetItem *item =
            parents.isEmpty() ? new QTreeWidgetItem(m_fields) : new QTreeWidgetItem(parents.last());
        item->setText(0, field.name);
        item->setText(1, field.value);
        item->setToolTip(1, field.value);
        item->setData(0, kFieldRole, i);
        parents << item;
    }
    // 展开到规约下面一层（APCI、ASDU 这一级），再往下的字段点开看。
    m_fields->expandToDepth(1);
    m_hex->setPlainText(hexDump(record.raw));
    highlightBytes(-1, 0);
}

void MonitorRecordDetail::clear() {
    m_current.clear();
    m_fields->clear();
    m_hex->clear();
}

void MonitorRecordDetail::setOrientation(Qt::Orientation orientation) {
    m_split->setOrientation(orientation);
    fitSplit();
}

void MonitorRecordDetail::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    fitSplit();
}

/* 左右排时原文区给足一整行（偏移、16 字节、字符）的宽度，余下给解析，解析至少占三分之一；
 * 上下排时解析在上、占多一些：原文通常只有几行。 */
void MonitorRecordDetail::fitSplit() {
    if (m_split->orientation() == Qt::Vertical) {
        const int total = m_split->height();
        m_split->setSizes(QList<int>() << total * 3 / 5 << total - total * 3 / 5);
        return;
    }
    const int total = m_split->width();
    const int line = m_hex->fontMetrics().averageCharWidth() * (kAsciiStart + kBytesPerLine + 2);
    const int hex = qMin(line + m_hex->frameWidth() * 2 +
                             m_hex->verticalScrollBar()->sizeHint().width(),
                         total * 2 / 3);
    m_split->setSizes(QList<int>() << total - hex << hex);
}

QString MonitorRecordDetail::hexDump(const QByteArray &raw) {
    QStringList lines;
    for (int start = 0; start < raw.size(); start += kBytesPerLine) {
        QString hex;
        QString text;
        for (int i = 0; i < kBytesPerLine; ++i) {
            if (start + i < raw.size()) {
                const unsigned char byte = static_cast<unsigned char>(raw.at(start + i));
                hex += QStringLiteral("%1 ").arg(byte, 2, 16, QLatin1Char('0')).toUpper();
                text += QLatin1Char(byte >= 0x20 && byte < 0x7f ? char(byte) : '.');
            } else {
                hex += QStringLiteral("   ");
            }
        }
        lines << QStringLiteral("%1  ").arg(start, 4, 16, QLatin1Char('0')).toUpper() + hex +
                     QLatin1Char(' ') + text;
    }
    return lines.join(QLatin1Char('\n'));
}

/* 选中的解析项对应的字节在十六进制和字符两处都加底色；跨行时每行一段。 */
void MonitorRecordDetail::highlightBytes(int offset, int length) {
    QList<QTextEdit::ExtraSelection> selections;
    QTextCharFormat format;
    format.setBackground(
        ui::StatusColors::background(palette(), ui::StatusTone::Maintenance, true));
    for (int byte = qMax(0, offset); offset >= 0 && byte < offset + length;) {
        const int line = byte / kBytesPerLine;
        const int first = byte % kBytesPerLine;
        const int last = qMin(kBytesPerLine - 1, first + (offset + length - 1 - byte));
        const QTextBlock block = m_hex->document()->findBlockByNumber(line);
        if (!block.isValid()) {
            break;
        }
        const int spans[2][2] = {{kHexStart + first * 3, kHexStart + last * 3 + 2},
                                 {kAsciiStart + first, kAsciiStart + last + 1}};
        for (int s = 0; s < 2; ++s) {
            QTextEdit::ExtraSelection selection;
            selection.format = format;
            selection.cursor = QTextCursor(block);
            selection.cursor.setPosition(block.position() + spans[s][0]);
            selection.cursor.setPosition(block.position() + spans[s][1], QTextCursor::KeepAnchor);
            selections << selection;
        }
        byte += last - first + 1;
    }
    m_hex->setExtraSelections(selections);
    m_highlighted = 0;
    for (int i = 0; i < selections.size(); i += 2) {
        m_highlighted += (selections.at(i).cursor.selectionEnd() -
                          selections.at(i).cursor.selectionStart() + 1) /
                         3;
    }
}

int MonitorRecordDetail::selectField(int index) {
    QTreeWidgetItemIterator it(m_fields);
    while (*it != nullptr) {
        if ((*it)->data(0, kFieldRole).toInt() == index) {
            m_fields->setCurrentItem(*it);
            return m_highlighted;
        }
        ++it;
    }
    return 0;
}

}  // namespace proto_page
}  // namespace arp
