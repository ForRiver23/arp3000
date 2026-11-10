#include "record_dialog.h"

#include "column_labels.h"
#include "field_rules.h"
#include "schema.h"
#include "store.h"
#include "studio_style.h"
#include "studio_ui.h"

#include <QEvent>

#include <QCheckBox>
#include <QComboBox>
#include <QFontMetrics>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

namespace arp {
namespace studio {

namespace {

class FieldScroll : public QScrollArea {
public:
    explicit FieldScroll(QWidget* parent)
        : QScrollArea(parent) {
        setWidgetResizable(true);
        setFrameShape(QFrame::NoFrame);
    }

    QSize sizeHint() const override {
        const QFontMetrics metrics(font());
        const int width = metrics.averageCharWidth() * 64;
        const int height = metrics.height() * 22;
        if (width < 1 || height < 1) {
            return QScrollArea::sizeHint();
        }
        return QSize(width, height);
    }
};

QComboBox* portTypeCombo(const QString& stored) {
    QComboBox* box = new QComboBox;
    box->addItem(StudioUi::tr("1 串口"), QString::fromLatin1("1"));
    box->addItem(StudioUi::tr("2 网口"), QString::fromLatin1("2"));
    box->addItem(StudioUi::tr("3 控制器局域网"), QString::fromLatin1("3"));
    int index = box->findData(stored);
    if (index < 0 && !stored.isEmpty()) {
        box->addItem(stored, stored);
        index = box->count() - 1;
    }
    if (index >= 0) {
        box->setCurrentIndex(index);
    }
    return box;
}

QComboBox* protocolCombo(StudioStore* store, const QString& stored) {
    QComboBox* box = new QComboBox;
    const int count = store->rowCount(QLatin1String("PROTOCOLS"));
    for (int row = 0; row < count; ++row) {
        const QString id = store->cell(QLatin1String("PROTOCOLS"), row, QLatin1String("PROTOCOLID"));
        const QString name = store->cell(QLatin1String("PROTOCOLS"), row, QLatin1String("PROTOCOLNAME"));
        box->addItem(id + QLatin1Char(' ') + name, id);
    }
    int index = box->findData(stored);
    if (index < 0 && !stored.isEmpty()) {
        box->addItem(stored, stored);
        index = box->count() - 1;
    }
    if (index >= 0) {
        box->setCurrentIndex(index);
    }
    return box;
}

}  // namespace

RecordDialog::RecordDialog(StudioStore* store, const QString& table, const QVector<QString>& values,
                           int editIndex, QWidget* parent)
    : QDialog(parent),
      m_store(store),
      m_table(table),
      m_editIndex(editIndex),
      m_original(values),
      m_committed(false) {
    setWindowTitle((editIndex < 0 ? StudioUi::tr("新增 %1") : StudioUi::tr("修改 %1")).arg(tableLabel(table)));
    const TableDef* def = findTable(table);

    FieldScroll* scroll = new FieldScroll(this);
    QWidget* host = new QWidget(scroll);
    QFormLayout* form = new QFormLayout(host);
    StudioStyle::polish(form);
    form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);

    const int columns = def == nullptr ? 0 : def->columns.size();
    for (int i = 0; i < columns; ++i) {
        const ColumnDef& column = def->columns.at(i);
        const QString stored = i < values.size() ? values.at(i) : QString();
        QLabel* label = new QLabel(columnLabel(column.name), host);
        label->setObjectName(QString::fromLatin1("label.") + column.name);
        QWidget* editor = nullptr;

        if (isPasswordColumn(table, column.name)) {
            QWidget* box = new QWidget(host);
            QVBoxLayout* layout = new QVBoxLayout(box);
            StudioStyle::polish(layout);
            QLabel* state = new QLabel(passwordDisplay(stored), box);
            state->setObjectName(QString::fromLatin1("status.PASSWORD"));
            QLineEdit* edit = new QLineEdit(box);
            edit->setObjectName(QString::fromLatin1("edit.PASSWORD"));
            edit->setEchoMode(QLineEdit::Password);
            edit->setText(QString());
            edit->setPlaceholderText(StudioUi::tr("留空则不修改，不回显原值"));
            edit->setMinimumWidth(StudioStyle::fieldWidth());
            QCheckBox* clear = new QCheckBox(StudioUi::tr("清除口令"), box);
            clear->setObjectName(QString::fromLatin1("edit.PASSWORD.clear"));
            layout->addWidget(state);
            layout->addWidget(edit);
            layout->addWidget(clear);
            editor = box;
            m_editors.append(edit);
            m_clears.append(clear);
        } else if (column.kind == ColumnKind::Blob || isHiddenAddress(table, column.name)) {
            QLabel* fixed = new QLabel(host);
            if (isHiddenAddress(table, column.name)) {
                fixed->setText(StudioUi::tr("不写入地址"));
            } else if (stored.isEmpty()) {
                fixed->setText(QString());
            } else {
                fixed->setText(StudioUi::tr("二进制"));
            }
            fixed->setProperty("raw", stored);
            editor = fixed;
            m_editors.append(fixed);
            m_clears.append(nullptr);
        } else if (table == QLatin1String("CFGCOMMPORT") && column.name == QLatin1String("PORTTYPE")) {
            QComboBox* box = portTypeCombo(stored);
            box->setObjectName(QString::fromLatin1("edit.PORTTYPE"));
            box->setMinimumWidth(StudioStyle::fieldWidth());
            editor = box;
            m_editors.append(box);
            m_clears.append(nullptr);
        } else if (table == QLatin1String("CFGCOMMPORT") && column.name == QLatin1String("PORTPROTOCOLID")) {
            QComboBox* box = protocolCombo(store, stored);
            box->setObjectName(QString::fromLatin1("edit.PORTPROTOCOLID"));
            box->setMinimumWidth(StudioStyle::fieldWidth());
            editor = box;
            m_editors.append(box);
            m_clears.append(nullptr);
        } else {
            QLineEdit* edit = new QLineEdit(stored, host);
            edit->setObjectName(QString::fromLatin1("edit.") + column.name);
            edit->setMinimumWidth(StudioStyle::fieldWidth());
            if (column.name == def->primaryKey && editIndex >= 0) {
                edit->setReadOnly(true);
            }
            if (column.kind == ColumnKind::Date) {
                edit->setPlaceholderText(StudioUi::tr("日期时间"));
            }
            editor = edit;
            m_editors.append(edit);
            m_clears.append(nullptr);
        }
        label->setBuddy(editor);
        form->addRow(label, editor);
    }
    scroll->setWidget(host);

    QPushButton* ok = new QPushButton(StudioUi::tr("确定"), this);
    QPushButton* cancel = new QPushButton(StudioUi::tr("取消"), this);
    connect(ok, SIGNAL(clicked(bool)), this, SLOT(onOk()));
    connect(cancel, SIGNAL(clicked(bool)), this, SLOT(reject()));

    QHBoxLayout* buttons = new QHBoxLayout;
    StudioStyle::polish(buttons);
    buttons->addStretch(1);
    buttons->addWidget(ok);
    buttons->addWidget(cancel);

    QVBoxLayout* root = new QVBoxLayout(this);
    StudioStyle::polish(root);
    root->addWidget(scroll, 1);
    root->addLayout(buttons);
}

QVector<QString> RecordDialog::collect() const {
    QVector<QString> values = m_original;
    const TableDef* def = findTable(m_table);
    if (def == nullptr) {
        return values;
    }
    if (values.size() < def->columns.size()) {
        values.resize(def->columns.size());
    }
    for (int i = 0; i < def->columns.size() && i < m_editors.size(); ++i) {
        const ColumnDef& column = def->columns.at(i);
        QWidget* editor = m_editors.at(i);
        if (isPasswordColumn(m_table, column.name)) {
            QLineEdit* edit = qobject_cast<QLineEdit*>(editor);
            QCheckBox* clear = m_clears.at(i);
            const QString typed = edit == nullptr ? QString() : edit->text();
            const bool clearFlag = clear != nullptr && clear->isChecked();
            const QString original = i < m_original.size() ? m_original.at(i) : QString();
            values[i] = commitPassword(original, typed, clearFlag);
            continue;
        }
        QComboBox* combo = qobject_cast<QComboBox*>(editor);
        if (combo != nullptr) {
            values[i] = combo->currentData().toString();
            continue;
        }
        QLineEdit* edit = qobject_cast<QLineEdit*>(editor);
        if (edit != nullptr) {
            values[i] = edit->text().trimmed();
            continue;
        }
        if (editor != nullptr) {
            values[i] = editor->property("raw").toString();
        }
    }
    return values;
}

void RecordDialog::clearSecrets() {
    for (int i = 0; i < m_editors.size(); ++i) {
        QLineEdit* edit = qobject_cast<QLineEdit*>(m_editors.at(i));
        if (edit != nullptr && edit->echoMode() == QLineEdit::Password) {
            edit->clear();
        }
    }
}

bool RecordDialog::submit(QString* error) {
    const QVector<QString> collected = collect();
    QVector<QString> normalized;
    if (!m_store->validate(m_table, collected, m_editIndex, &normalized, error)) {
        return false;
    }
    m_result = normalized;
    m_committed = true;
    clearSecrets();
    return true;
}

void RecordDialog::changeEvent(QEvent* event) {
    QDialog::changeEvent(event);
    if (event->type() != QEvent::LanguageChange) {
        return;
    }
    setWindowTitle((m_editIndex < 0 ? StudioUi::tr("新增 %1") : StudioUi::tr("修改 %1")).arg(tableLabel(m_table)));
    const TableDef* def = findTable(m_table);
    if (def == nullptr) {
        return;
    }
    for (int i = 0; i < def->columns.size(); ++i) {
        const ColumnDef& column = def->columns.at(i);
        QLabel* label = findChild<QLabel*>(QString::fromLatin1("label.") + column.name);
        if (label != nullptr) {
            label->setText(columnLabel(column.name));
        }
        if (column.kind != ColumnKind::Date) {
            continue;
        }
        QLineEdit* edit = findChild<QLineEdit*>(QString::fromLatin1("edit.") + column.name);
        if (edit != nullptr) {
            edit->setPlaceholderText(StudioUi::tr("日期时间"));
        }
    }
}

void RecordDialog::onOk() {
    QString error;
    if (!submit(&error)) {
        QMessageBox box(this);
        box.setIcon(QMessageBox::Warning);
        box.setWindowTitle(StudioUi::tr("无法保存"));
        box.setText(error);
        box.addButton(StudioUi::tr("确定"), QMessageBox::AcceptRole);
        box.exec();
        return;
    }
    accept();
}

bool RecordDialog::committed() const {
    return m_committed;
}

int RecordDialog::editIndex() const {
    return m_editIndex;
}

QVector<QString> RecordDialog::values() const {
    return m_result;
}

}  // namespace studio
}  // namespace arp

