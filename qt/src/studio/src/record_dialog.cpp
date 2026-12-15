#include "record_dialog.h"

#include "arp/ui/metrics.h"
#include "arp/ui/widgets.h"
#include "column_labels.h"
#include "field_rules.h"
#include "arp/studio/schema.h"
#include "studio_ui.h"

#include <QDialogButtonBox>
#include <QFontMetrics>
#include <QFormLayout>
#include <QGuiApplication>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QVBoxLayout>
#include <QWindow>

namespace arp {
namespace studio {

namespace {

/* 字段多时放进滚动区。建议尺寸按字体量：约 64 个字宽、22 行高。 */
class FieldScroll : public QScrollArea {
public:
    explicit FieldScroll(QWidget *parent) : QScrollArea(parent) {
        setWidgetResizable(true);
        setFrameShape(QFrame::NoFrame);
    }

    QSize sizeHint() const override {
        const QFontMetrics metrics(font());
        return QSize(metrics.averageCharWidth() * 64,
                     arp::ui::Metrics::rowHeight(metrics) * 16);
    }
};

}  // namespace

RecordDialog::RecordDialog(const QString &table, const RecordRow &values, bool existing,
                           bool editable, QWidget *parent)
    : QDialog(parent), m_table(table), m_original(values), m_result(values) {
    setObjectName(QStringLiteral("record.dialog"));
    setWindowTitle(StudioUi::tr("%1记录").arg(tableLabel(table)));
    const TableDef *def = findTable(table);

    FieldScroll *scroll = new FieldScroll(this);
    QWidget *host = new QWidget(scroll);
    QFormLayout *form = new QFormLayout(host);
    form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    form->setSpacing(arp::ui::Metrics::gap());
    const int minimum = fontMetrics().averageCharWidth() * 24;
    for (int i = 0; def != nullptr && i < def->columns.size(); ++i) {
        const ColumnDef &column = def->columns.at(i);
        const QString stored = values.value(i);
        QLabel *label = new QLabel(columnLabel(column.name), host);
        label->setToolTip(column.name);
        QLineEdit *edit = new QLineEdit(presentationText(column, table, stored), host);
        edit->setObjectName(QStringLiteral("edit.") + column.name);
        edit->setMinimumWidth(minimum);
        const bool locked = !editable || column.kind == ColumnKind::Blob ||
                            isPasswordColumn(table, column.name) ||
                            (existing && column.name == def->primaryKey);
        edit->setReadOnly(locked);
        if (column.kind == ColumnKind::Date) {
            edit->setPlaceholderText(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        }
        label->setBuddy(edit);
        form->addRow(label, edit);
        m_editors.append(edit);
    }
    scroll->setWidget(host);

    QDialogButtonBox *buttons = new QDialogButtonBox(this);
    QPushButton *ok = buttons->addButton(StudioUi::tr("确定"), QDialogButtonBox::AcceptRole);
    buttons->addButton(editable ? StudioUi::tr("取消") : StudioUi::tr("关闭"),
                       QDialogButtonBox::RejectRole);
    ok->setVisible(editable);
    connect(buttons, &QDialogButtonBox::accepted, this, &RecordDialog::onAccept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setSpacing(arp::ui::Metrics::gap());
    root->addWidget(scroll, 1);
    root->addWidget(buttons);
    QSize size = sizeHint();
    const QScreen *screen =
        (parentWidget() != nullptr && parentWidget()->window() != nullptr &&
         parentWidget()->window()->windowHandle() != nullptr)
            ? parentWidget()->window()->windowHandle()->screen()
            : QGuiApplication::primaryScreen();
    if (screen != nullptr) {
        size = size.boundedTo(screen->availableGeometry().size() * 9 / 10);
    }
    const QWidget *hostWindow = parentWidget() != nullptr ? parentWidget()->window() : nullptr;
    if (hostWindow != nullptr && hostWindow->isVisible() && hostWindow->width() > 0 &&
        hostWindow->height() > 0) {
        size = size.boundedTo(hostWindow->size() * 9 / 10);
    }
    resize(size);
}

RecordRow RecordDialog::values() const {
    return m_result;
}

RecordRow RecordDialog::collect() const {
    RecordRow values = m_original;
    for (int i = 0; i < m_editors.size() && i < values.size(); ++i) {
        if (!m_editors.at(i)->isReadOnly()) {
            values[i] = m_editors.at(i)->text().trimmed();
        }
    }
    return values;
}

void RecordDialog::onAccept() {
    const TableDef *def = findTable(m_table);
    RecordRow values = collect();
    for (int i = 0; def != nullptr && i < def->columns.size(); ++i) {
        const ColumnDef &column = def->columns.at(i);
        QString error;
        QString normalized;
        if (!checkField(m_table, column, column.name == def->primaryKey, values.at(i),
                        &normalized, &error)) {
            arp::ui::Notice::warning(this, StudioUi::tr("无法确定"), error);
            m_editors.at(i)->setFocus();
            return;
        }
        if (column.kind != ColumnKind::Blob && !isPasswordColumn(m_table, column.name)) {
            values[i] = normalized;
        }
    }
    m_result = values;
    accept();
}

}  // namespace studio
}  // namespace arp
