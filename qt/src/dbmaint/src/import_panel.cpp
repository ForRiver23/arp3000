#include "import_panel.h"

#include "archive_runner.h"
#include "arp/db/database.h"
#include "arp/dbmaint/package_service.h"
#include "arp/dbmaint/table_titles.h"
#include "arp/ui/widgets.h"
#include "session.h"
#include "style.h"

#include <QComboBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace arp {
namespace dbmaint {

namespace {

QTableWidgetItem *cell(const QString &text, bool number) {
    QTableWidgetItem *item = new QTableWidgetItem(text);
    item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    if (number) {
        item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    }
    return item;
}

}  // namespace

class ImportPanel::OperationGuard {
public:
    explicit OperationGuard(ImportPanel *panel)
        : m_panel(panel) {
        if (!m_panel.isNull()) {
            m_panel->m_running = true;
            m_panel->updateInputs();
            emit m_panel->busyChanged(true);
        }
    }

    ~OperationGuard() {
        if (m_panel.isNull()) {
            return;
        }
        m_panel->m_activeRunner = nullptr;
        m_panel->m_running = false;
        if (m_panel->m_hasPendingDatabase) {
            arp::db::Database *pending = m_panel->m_pendingDatabase;
            m_panel->m_pendingDatabase = nullptr;
            m_panel->m_hasPendingDatabase = false;
            m_panel->applyDatabase(pending);
        } else {
            m_panel->updateInputs();
        }
        emit m_panel->busyChanged(false);
    }

private:
    OperationGuard(const OperationGuard &) = delete;
    OperationGuard &operator=(const OperationGuard &) = delete;

    QPointer<ImportPanel> m_panel;
};

ImportPanel::ImportPanel(QWidget *parent)
    : QWidget(parent)
    , m_database(nullptr)
    , m_pendingDatabase(nullptr)
    , m_hasPendingDatabase(false)
    , m_busy(false)
    , m_running(false)
    , m_editable(true)
    , m_activeRunner(nullptr)
    , m_previewRows(0)
    , m_previewConflicts(0) {
    QVBoxLayout *layout = Style::page(this);
    layout->addWidget(Style::title(tr("配置库导入"), this));
    layout->addWidget(Style::hint(
        tr("先预览：核对文件内容并与库里已有的数据比对，没有问题才能导入。导入一次做完，中途出错时库保持原样。"
           "导入前建议先备份。"),
        this));
    m_state = Style::hint(QString(), this);
    layout->addWidget(m_state);

    QFormLayout *form = new QFormLayout();
    Style::polish(form);
    QHBoxLayout *fileRow = new QHBoxLayout();
    Style::polish(fileRow);
    m_path = new QLineEdit(this);
    m_path->setPlaceholderText(tr("数据包或表格文件"));
    m_browse = Style::button(tr("浏览…"), false, this);
    fileRow->addWidget(m_path, 1);
    fileRow->addWidget(m_browse);
    form->addRow(tr("文件"), fileRow);
    m_table = new QComboBox(this);
    const QStringList tables = titledConfigTables();
    for (const QString &table : tables) {
        m_table->addItem(tableTitle(table), table);
    }
    form->addRow(tr("表格内容"), m_table);
    m_policy = new QComboBox(this);
    m_policy->addItem(tr("遇到内容不同的同编号数据时停止"), static_cast<int>(ConflictPolicy::Stop));
    m_policy->addItem(tr("保留库里已有的数据，只加新的"), static_cast<int>(ConflictPolicy::Skip));
    m_policy->addItem(tr("用文件内容覆盖库里同编号的数据"), static_cast<int>(ConflictPolicy::Overwrite));
    m_policy->addItem(tr("先清除范围内原有的数据再导入"), static_cast<int>(ConflictPolicy::Replace));
    form->addRow(tr("冲突处理"), m_policy);
    layout->addWidget(Style::column(form, this));

    // 按钮紧跟表单（先预览、再导入），下面是预览结果，不用滚到页底才找得到按钮。
    QHBoxLayout *buttons = new QHBoxLayout();
    Style::polish(buttons);
    m_preview = Style::button(tr("预览"), false, this);
    m_preview->setObjectName(QStringLiteral("import.preview"));
    m_commit = Style::button(tr("导入"), true, this);
    m_commit->setObjectName(QStringLiteral("import.run"));
    buttons->addWidget(m_preview);
    buttons->addWidget(m_commit);
    buttons->addStretch(1);
    layout->addLayout(buttons);

    m_grid = new QTableWidget(0, 6, this);
    m_grid->setHorizontalHeaderLabels(QStringList() << tr("内容") << tr("文件行数") << tr("新增") << tr("相同")
                                                    << tr("不同") << tr("问题"));
    m_grid->verticalHeader()->setVisible(false);
    Style::prepareView(m_grid);
    layout->addWidget(m_grid, 1);
    m_problems = new QPlainTextEdit(this);
    m_problems->setReadOnly(true);
    m_problems->setPlaceholderText(tr("预览发现的问题列在这里"));
    m_problems->setMaximumHeight(fontMetrics().height() * 6);
    layout->addWidget(m_problems);
    m_result = Style::result(this);
    layout->addWidget(m_result);

    connect(m_browse, &QPushButton::clicked, this, [this]() { browse(); });
    connect(m_path, &QLineEdit::textChanged, this, [this]() { updateInputs(); });
    connect(m_table, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this,
            [this](int) { updateInputs(); });
    connect(m_preview, &QPushButton::clicked, this, [this]() { runPreview(); });
    connect(m_commit, &QPushButton::clicked, this, [this]() { runImport(); });
    setDatabase(nullptr);
}

void ImportPanel::setBusy(bool busy) {
    m_busy = busy;
    updateInputs();
}

void ImportPanel::setDatabase(arp::db::Database *database) {
    if (m_running) {
        m_pendingDatabase = database;
        m_hasPendingDatabase = true;
        if (database != m_database) {
            cancelActiveOperation();
        }
        return;
    }
    applyDatabase(database);
}

void ImportPanel::applyDatabase(arp::db::Database *database) {
    m_database = database;
    const bool ready = database != nullptr && database->isOpen();
    m_state->setText(ready ? QString() : tr("连接配置库后才能导入。"));
    m_state->setVisible(!ready);
    m_previewed.clear();
    updateInputs();
}

bool ImportPanel::isRunning() const {
    return m_running;
}

void ImportPanel::cancelActiveOperation() {
    if (m_activeRunner != nullptr) {
        m_activeRunner->requestCancel();
    }
}

bool ImportPanel::isTableFile() const {
    return m_path->text().trimmed().endsWith(QLatin1String(".csv"), Qt::CaseInsensitive);
}

QString ImportPanel::previewKey() const {
    return m_path->text().trimmed() + QLatin1Char('\n') + (isTableFile() ? m_table->currentData().toString() : QString());
}

void ImportPanel::setEditable(bool editable) {
    m_editable = editable;
    updateInputs();
}

void ImportPanel::updateInputs() {
    const bool busy = m_busy || m_running;
    const bool ready = !busy && m_database != nullptr && m_database->isOpen();
    m_table->setEnabled(!busy && isTableFile());
    m_policy->setEnabled(!busy);
    m_path->setEnabled(!busy);
    m_browse->setEnabled(!busy);
    m_preview->setEnabled(ready);
    m_commit->setEnabled(ready && m_editable && !m_previewed.isEmpty() && m_previewed == previewKey());
}

void ImportPanel::browse() {
    if (m_busy || m_running) {
        return;
    }
    QPointer<ImportPanel> self(this);
    QString path;
    {
        OperationGuard guard(this);
        path = QFileDialog::getOpenFileName(this, tr("选择要导入的文件"), m_path->text(),
                                            tr("数据包或表格文件 (*.arpdat *.csv)"));
    }
    if (self.isNull()) {
        return;
    }
    if (!path.isEmpty()) {
        m_path->setText(path);
    }
}

void ImportPanel::runPreview() {
    if (m_busy || m_running || m_database == nullptr || !m_database->isOpen()) {
        return;
    }
    m_previewed.clear();
    m_grid->setRowCount(0);
    m_problems->clear();
    const QString path = m_path->text().trimmed();
    if (path.isEmpty()) {
        Style::showResult(m_result, false, tr("先选择要导入的文件"));
        updateInputs();
        return;
    }
    const bool tableFile = isTableFile();
    const QString tableName = m_table->currentData().toString();
    ImportPreview preview;
    QString error;
    bool ok = false;
    QPointer<ImportPanel> self(this);
    {
        OperationGuard guard(this);
        ScopedArchiveDb opDb(m_database, &error);
        if (opDb.database() != nullptr) {
            if (tableFile) {
                ok = previewTableCsv(opDb.database(), tableName, path, &preview, &error);
            } else {
                ArchiveRunner runner(this, tr("正在预览"));
                if (!self.isNull()) {
                    m_activeRunner = &runner;
                }
                ok = previewPackage(opDb.database(), path, &preview, &runner, &error);
                if (!self.isNull()) {
                    m_activeRunner = nullptr;
                }
            }
        }
    }
    if (self.isNull()) {
        return;
    }
    if (!ok) {
        Style::showResult(m_result, false, tr("预览失败：%1").arg(error));
        updateInputs();
        return;
    }
    m_previewRows = 0;
    m_previewConflicts = preview.conflicts();
    QStringList problems = preview.problems;
    for (const TablePreview &table : preview.tables) {
        const int row = m_grid->rowCount();
        m_grid->insertRow(row);
        m_grid->setItem(row, 0, cell(tableTitle(table.table), false));
        m_grid->setItem(row, 1, cell(QString::number(table.fileRows), true));
        m_grid->setItem(row, 2, cell(QString::number(table.newRows), true));
        m_grid->setItem(row, 3, cell(QString::number(table.sameRows), true));
        m_grid->setItem(row, 4, cell(QString::number(table.differentRows), true));
        m_grid->setItem(row, 5, cell(QString::number(table.problemCount), true));
        m_previewRows += table.fileRows;
        for (const QString &problem : table.problems) {
            problems.append(QStringLiteral("%1：%2").arg(tableTitle(table.table), problem));
        }
    }
    m_problems->setPlainText(problems.join(QLatin1Char('\n')));
    if (!preview.valid()) {
        Style::showResult(m_result, false, tr("文件有问题（见上），修正后重新预览"));
    } else {
        m_previewed = previewKey();
        Style::showResult(m_result, true,
                                 tr("预览通过：共 %1 行，其中 %2 行与库里同编号的数据内容不同").arg(m_previewRows).arg(m_previewConflicts));
    }
    updateInputs();
}

void ImportPanel::runImport() {
    if (m_busy || m_running || !m_editable || m_database == nullptr || !m_database->isOpen()
        || m_previewed != previewKey()) {
        return;
    }
    const ConflictPolicy policy = static_cast<ConflictPolicy>(m_policy->currentData().toInt());
    const bool tableFile = isTableFile();
    const QString tableName = m_table->currentData().toString();
    const QString path = m_path->text().trimmed();
    QString error;
    ArchiveSummary summary;
    bool ok = false;
    QPointer<ImportPanel> self(this);
    {
        OperationGuard guard(this);
        if (!ui::Notice::confirmAction(
                this, tr("确认导入"),
                tr("按「%1」导入 %2 行，其中 %3 行与库里内容不同。导入一次做完，出错时库保持原样。")
                    .arg(m_policy->currentText())
                    .arg(m_previewRows)
                    .arg(m_previewConflicts),
                tr("导入"))) {
            return;
        }
        if (self.isNull() || m_database == nullptr || !m_database->isOpen()) {
            return;
        }
        ScopedArchiveDb opDb(m_database, &error);
        if (opDb.database() != nullptr) {
            ArchiveRunner runner(this, tr("正在导入"));
            if (!self.isNull()) {
                m_activeRunner = &runner;
            }
            ok = tableFile ? importTableCsv(opDb.database(), tableName, path, policy,
                                            &runner, &summary, &error)
                           : importPackage(opDb.database(), path, policy, &runner, &summary, &error);
            if (!self.isNull()) {
                m_activeRunner = nullptr;
            }
        }
    }
    if (self.isNull()) {
        return;
    }
    m_previewed.clear();
    updateInputs();
    Style::showResult(m_result, ok,
                             ok ? tr("已导入：新增 %1 行，覆盖 %2 行，保留 %3 行，清除 %4 行")
                                      .arg(summary.inserted)
                                      .arg(summary.updated)
                                      .arg(summary.skipped)
                                      .arg(summary.deleted)
                                : tr("导入失败，库保持原样：%1").arg(error));
}

}  // namespace dbmaint
}  // namespace arp
