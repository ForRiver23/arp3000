#include "arp/proto_page/monitor_record_detail.h"

#include "arp/proto_page/proto_page_ui.h"
#include "arp/ui/icons.h"
#include "arp/ui/metrics.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/text_role.h"

#include <QApplication>
#include <QClipboard>
#include <QFontDatabase>
#include <QFontInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPlainTextEdit>
#include <QResizeEvent>
#include <QScrollBar>
#include <QSplitter>
#include <QStringList>
#include <QTextBlock>
#include <QTextCursor>
#include <QToolButton>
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
    : QWidget(parent),
      m_hexMeta(nullptr),
      m_copyHex(nullptr),
      m_parser(nullptr),
      m_highlighted(0) {
    setObjectName(QStringLiteral("MonitorRecordDetail"));
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    m_split = new QSplitter(Qt::Horizontal, this);
    m_split->setObjectName(QStringLiteral("MonitorDetailSplit"));
    m_fields = new QTreeWidget(m_split);
    m_fields->setObjectName(QStringLiteral("MonitorParseTree"));
    m_fields->setColumnCount(2);
    m_fields->setHeaderLabels(QStringList() << tr("解析") << tr("取值"));
    m_fields->setAlternatingRowColors(true);
    m_fields->setUniformRowHeights(true);
    m_fields->setIndentation(qMax(12, ui::Metrics::treeIndent(m_fields->fontMetrics()) - 4));
    m_fields->header()->setSectionResizeMode(0, QHeaderView::Interactive);
    m_fields->header()->setStretchLastSection(true);

    QWidget *hexPane = new QWidget(m_split);
    QVBoxLayout *hexLayout = new QVBoxLayout(hexPane);
    hexLayout->setContentsMargins(0, 0, 0, 0);
    hexLayout->setSpacing(ui::Metrics::gap() / 2);
    QHBoxLayout *hexBar = new QHBoxLayout;
    hexBar->setContentsMargins(0, 0, 0, 0);
    hexBar->setSpacing(ui::Metrics::gap());
    m_hexMeta = new QLabel(tr("十六进制原文"), hexPane);
    m_hexMeta->setObjectName(QStringLiteral("MonitorHexMeta"));
    ui::TextRoles::apply(m_hexMeta, ui::TextRole::Hint);
    m_copyHex = new QToolButton(hexPane);
    m_copyHex->setObjectName(QStringLiteral("MonitorHexCopyButton"));
    m_copyHex->setText(tr("复制原文"));
    m_copyHex->setIcon(ui::Icons::icon(ui::IconKind::Copy));
    m_copyHex->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_copyHex->setAutoRaise(true);
    m_copyHex->setEnabled(false);
    connect(m_copyHex, &QToolButton::clicked, this, [this]() {
        if (m_raw.isEmpty()) {
            return;
        }
        QStringList bytes;
        bytes.reserve(m_raw.size());
        for (int i = 0; i < m_raw.size(); ++i) {
            const unsigned char b = static_cast<unsigned char>(m_raw.at(i));
            bytes << QStringLiteral("%1").arg(b, 2, 16, QLatin1Char('0')).toUpper();
        }
        QApplication::clipboard()->setText(bytes.join(QLatin1Char(' ')));
    });
    hexBar->addWidget(m_hexMeta, 1);
    hexBar->addWidget(m_copyHex);
    hexLayout->addLayout(hexBar);

    m_hex = new QPlainTextEdit(hexPane);
    m_hex->setObjectName(QStringLiteral("MonitorHexView"));
    m_hex->setReadOnly(true);
    m_hex->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_hex->setFont(monospaceFont(font()));
    hexLayout->addWidget(m_hex, 1);

    m_split->addWidget(m_fields);
    m_split->addWidget(hexPane);
    m_split->setStretchFactor(0, 11);
    m_split->setStretchFactor(1, 9);
    layout->addWidget(m_split);
    connect(m_split, &QSplitter::splitterMoved, this, [this](int, int) { fitFieldColumns(); });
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

/* 解析树按 level 挂父子；展开到规约字段层（含 APCI 控制域、ASDU 信息体），便于一眼读出数值。 */
void MonitorRecordDetail::setRecord(const MonitorRecord &record, const QString &portLabel) {
    m_raw = record.raw;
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
        item->setToolTip(0, field.name);
        item->setToolTip(1, field.value);
        item->setData(0, kFieldRole, i);
        parents << item;
    }
    m_fields->expandToDepth(2);
    m_hex->setPlainText(hexDump(record.raw));
    m_copyHex->setEnabled(!m_raw.isEmpty());
    highlightBytes(-1, 0);
    fitSplit();
}

void MonitorRecordDetail::clear() {
    m_raw.clear();
    m_current.clear();
    m_fields->clear();
    m_hex->clear();
    m_copyHex->setEnabled(false);
    updateHexMeta(-1, 0);
}

void MonitorRecordDetail::setOrientation(Qt::Orientation orientation) {
    m_split->setOrientation(orientation);
    fitSplit();
}

void MonitorRecordDetail::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    fitSplit();
}

/* 解析树第 0 列宽度按内容定宽，上限占目标宽度的 46%（保底足够容纳 4 层缩进和字段名），
 * 避免字段名被压成「...」，同时把一半以上宽度留给「取值」列。 */
void MonitorRecordDetail::fitFieldColumns(int availableWidth) {
    const int viewportW =
        availableWidth > 0 ? availableWidth : m_fields->viewport()->width();
    if (viewportW <= 0) {
        return;
    }
    m_fields->resizeColumnToContents(0);
    const int content = m_fields->columnWidth(0) + ui::Metrics::gap() * 2;
    const int chars = m_fields->fontMetrics().averageCharWidth();
    const int minCol0 = chars * 18;
    const int maxCol0 = qMax(minCol0, viewportW * 46 / 100);
    m_fields->setColumnWidth(0, qBound(minCol0, content, maxCol0));
}

/* 左右排时用等宽字体量出一整行原文（16 字节的十六进制加 ASCII，72 列）的宽度，放得下就整行给足，
 * 解析树至少留 40%；以前原文上限 43%（注释写的 46%），1440 宽的窗口里原文右边被截掉（2026-12-01）。
 * 上下排时解析在上占 62%、原文在下占 38%（常见报文只有几行十六进制）。 */
void MonitorRecordDetail::fitSplit() {
    if (m_split->orientation() == Qt::Vertical) {
        const int total = m_split->height();
        m_split->setSizes(QList<int>() << total * 62 / 100 << total - total * 62 / 100);
        fitFieldColumns(m_split->width() - m_fields->frameWidth() * 2 -
                        m_fields->verticalScrollBar()->sizeHint().width());
        return;
    }
    const int total = m_split->width();
    if (total <= 0) {
        return;
    }
    const QString sampleLine(kAsciiStart + kBytesPerLine + 1, QLatin1Char('0'));
    const int line = m_hex->fontMetrics().horizontalAdvance(sampleLine);
    const int needed = line + m_hex->frameWidth() * 2 +
                       m_hex->verticalScrollBar()->sizeHint().width() + 16;
    const int treeMin = total * 40 / 100;
    const int hex = qMin(needed, total - treeMin);
    const int treeWidth = qMax(0, total - hex - m_split->handleWidth());
    m_split->setSizes(QList<int>() << treeWidth << hex);
    fitFieldColumns(treeWidth - m_fields->frameWidth() * 2 -
                    m_fields->verticalScrollBar()->sizeHint().width());
}

void MonitorRecordDetail::updateHexMeta(int offset, int length) {
    if (m_hexMeta == nullptr) {
        return;
    }
    if (m_raw.isEmpty()) {
        m_hexMeta->setText(tr("十六进制原文"));
        return;
    }
    if (offset >= 0 && length > 0) {
        const int end = qMin(m_raw.size() - 1, offset + length - 1);
        m_hexMeta->setText(
            tr("十六进制原文 · 共 %1 字节 · 选中 0x%2..0x%3（%4 字节）")
                .arg(m_raw.size())
                .arg(QString::number(offset, 16).rightJustified(2, QLatin1Char('0')).toUpper())
                .arg(QString::number(end, 16).rightJustified(2, QLatin1Char('0')).toUpper())
                .arg(end - offset + 1));
    } else {
        m_hexMeta->setText(tr("十六进制原文 · 共 %1 字节").arg(m_raw.size()));
    }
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
    updateHexMeta(offset, m_highlighted > 0 ? m_highlighted : 0);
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
