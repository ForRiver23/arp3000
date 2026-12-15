#include "export_panel.h"

#include "archive_runner.h"
#include "arp/db/database.h"
#include "arp/dbmaint/package_service.h"
#include "arp/dbmaint/table_titles.h"
#include "session.h"
#include "style.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QVBoxLayout>

namespace arp {
namespace dbmaint {

class ExportPanel::OperationGuard {
public:
    explicit OperationGuard(ExportPanel *panel)
        : m_panel(panel) {
        if (!m_panel.isNull()) {
            m_panel->m_running = true;
            m_panel->updateEnabled();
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
            m_panel->updateEnabled();
        }
        emit m_panel->busyChanged(false);
    }

private:
    OperationGuard(const OperationGuard &) = delete;
    OperationGuard &operator=(const OperationGuard &) = delete;

    QPointer<ExportPanel> m_panel;
};

ExportPanel::ExportPanel(QWidget *parent)
    : QWidget(parent)
    , m_database(nullptr)
    , m_pendingDatabase(nullptr)
    , m_hasPendingDatabase(false)
    , m_busy(false)
    , m_running(false)
    , m_activeRunner(nullptr) {
    QVBoxLayout *layout = Style::page(this);
    layout->addWidget(Style::title(tr("配置库导出"), this));
    layout->addWidget(Style::hint(
        tr("数据包带上所选范围的全部内容（含画面、模板等文件内容），用来在系统之间搬配置；"
           "单表表格文件可以在表格软件里编辑后再导入。"),
        this));
    m_state = Style::hint(QString(), this);
    layout->addWidget(m_state);

    // 网格而不用 QFormLayout：Qt 5 的 QFormLayout 里藏起来的行还占着行距，换方式时会留下空当。
    QGridLayout *form = new QGridLayout();
    Style::polish(form);
    form->setHorizontalSpacing(Style::gap() * 3);
    form->setColumnStretch(1, 1);
    const auto addRow = [form](QLabel *caption, QWidget *field, bool grow) {
        const int row = form->rowCount();
        form->addWidget(caption, row, 0, Qt::AlignLeft | Qt::AlignVCenter);
        form->addWidget(field, row, 1, grow ? Qt::Alignment() : Qt::AlignLeft | Qt::AlignVCenter);
    };
    m_mode = new QComboBox(this);
    m_mode->setObjectName(QStringLiteral("export.mode"));
    m_mode->addItem(tr("单表表格文件"), ModeTable);
    m_mode->addItem(tr("按类别打包"), ModeCategories);
    m_mode->addItem(tr("按厂站打包"), ModeSite);
    m_mode->addItem(tr("模板打包"), ModeTemplate);
    addRow(new QLabel(tr("方式"), this), m_mode, false);
    m_table = new QComboBox(this);
    const QStringList tables = titledConfigTables();
    for (const QString &table : tables) {
        m_table->addItem(tableTitle(table), table);
    }
    m_tableCaption = new QLabel(tr("内容"), this);
    addRow(m_tableCaption, m_table, false);
    // 类别排成三列勾选框，一眼看全，不放进要滚动的列表。
    m_categoryBox = new QWidget(this);
    QGridLayout *grid = new QGridLayout(m_categoryBox);
    Style::polish(grid);
    const int columns = 3;
    for (const TableCategory &category : tableCategories()) {
        if (category.history) {
            continue;
        }
        QCheckBox *box = new QCheckBox(category.title, m_categoryBox);
        box->setProperty("tables", category.tables);
        const int at = m_categories.size();
        grid->addWidget(box, at / columns, at % columns);
        m_categories.append(box);
    }
    grid->setColumnStretch(columns, 1);
    m_categoryCaption = new QLabel(tr("类别"), this);
    addRow(m_categoryCaption, m_categoryBox, true);
    m_site = new QComboBox(this);
    m_site->setObjectName(QStringLiteral("export.site"));
    m_common = new QCheckBox(tr("同时带上设备类型、规约、图元等公共内容"), this);
    m_siteBox = new QWidget(this);
    QVBoxLayout *siteRows = new QVBoxLayout(m_siteBox);
    Style::polish(siteRows);
    siteRows->addWidget(m_site, 0, Qt::AlignLeft);
    siteRows->addWidget(m_common);
    m_siteCaption = new QLabel(tr("厂站"), this);
    addRow(m_siteCaption, m_siteBox, true);
    QWidget *fileBox = new QWidget(this);
    QHBoxLayout *fileRow = new QHBoxLayout(fileBox);
    Style::polish(fileRow);
    m_path = new QLineEdit(this);
    m_path->setObjectName(QStringLiteral("export.path"));
    m_path->setPlaceholderText(tr("导出到的文件"));
    m_browse = Style::button(tr("浏览…"), false, this);
    fileRow->addWidget(m_path, 1);
    fileRow->addWidget(m_browse);
    addRow(new QLabel(tr("文件"), this), fileBox, true);
    m_note = new QLineEdit(this);
    m_note->setPlaceholderText(tr("说明这份数据包的用途，不填写地址或口令"));
    m_noteCaption = new QLabel(tr("备注"), this);
    addRow(m_noteCaption, m_note, true);
    layout->addWidget(Style::column(form, this));

    QHBoxLayout *buttons = new QHBoxLayout();
    Style::polish(buttons);
    m_export = Style::button(tr("导出"), true, this);
    m_export->setObjectName(QStringLiteral("export.run"));
    buttons->addWidget(m_export);
    buttons->addStretch(1);
    layout->addLayout(buttons);
    m_result = Style::result(this);
    layout->addWidget(m_result);
    layout->addStretch(1);

    connect(m_mode, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this,
            [this](int) { updateMode(); });
    connect(m_browse, &QPushButton::clicked, this, [this]() { browse(); });
    connect(m_export, &QPushButton::clicked, this, [this]() { runExport(); });
    setDatabase(nullptr);
}

void ExportPanel::setBusy(bool busy) {
    m_busy = busy;
    updateEnabled();
}

bool ExportPanel::isRunning() const {
    return m_running;
}

void ExportPanel::cancelActiveOperation() {
    if (m_activeRunner != nullptr) {
        m_activeRunner->requestCancel();
    }
}

void ExportPanel::updateEnabled() {
    const bool busy = m_busy || m_running;
    m_export->setEnabled(!busy && m_database != nullptr && m_database->isOpen());
    m_browse->setEnabled(!busy);
    m_mode->setEnabled(!busy);
    m_table->setEnabled(!busy);
    m_categoryBox->setEnabled(!busy);
    m_siteBox->setEnabled(!busy);
    m_path->setEnabled(!busy);
    m_note->setEnabled(!busy);
}

void ExportPanel::setDatabase(arp::db::Database *database) {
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

void ExportPanel::applyDatabase(arp::db::Database *database) {
    m_database = database;
    const bool ready = database != nullptr && database->isOpen();
    m_state->setText(ready ? QString() : tr("连接配置库后才能导出。"));
    m_state->setVisible(!ready);
    updateEnabled();
    loadSites();
    updateMode();
}

/* 只显示这种方式要填的行：标签和输入一起藏，表单不留空行。 */
void ExportPanel::updateMode() {
    const int mode = m_mode->currentData().toInt();
    m_tableCaption->setVisible(mode == ModeTable);
    m_table->setVisible(mode == ModeTable);
    m_categoryCaption->setVisible(mode == ModeCategories);
    m_categoryBox->setVisible(mode == ModeCategories);
    m_siteCaption->setVisible(mode == ModeSite);
    m_siteBox->setVisible(mode == ModeSite);
    m_noteCaption->setVisible(mode != ModeTable);
    m_note->setVisible(mode != ModeTable);
}

/* 厂站列表：编号和名称都从厂站表读。 */
void ExportPanel::loadSites() {
    m_site->clear();
    if (m_database == nullptr || !m_database->isOpen()) {
        return;
    }
    QList<SiteEntry> sites;
    QString error;
    if (!arp::dbmaint::loadSites(m_database, &sites, &error)) {
        Style::showResult(m_result, false, error);
        return;
    }
    for (const SiteEntry &site : sites) {
        m_site->addItem(site.name, site.id);
    }
}

void ExportPanel::browse() {
    if (m_busy || m_running) {
        return;
    }
    const bool table = m_mode->currentData().toInt() == ModeTable;
    QPointer<ExportPanel> self(this);
    QString path;
    {
        OperationGuard guard(this);
        path = QFileDialog::getSaveFileName(
            this, tr("导出到"), m_path->text(), table ? tr("表格文件 (*.csv)") : tr("数据包 (*.arpdat)"));
    }
    if (self.isNull()) {
        return;
    }
    if (!path.isEmpty()) {
        m_path->setText(path);
    }
}

void ExportPanel::runExport() {
    if (m_busy || m_running || m_database == nullptr || !m_database->isOpen()) {
        return;
    }
    const QString path = m_path->text().trimmed();
    if (path.isEmpty()) {
        Style::showResult(m_result, false, tr("先选择导出到的文件"));
        return;
    }
    const int mode = m_mode->currentData().toInt();
    PackageScope scope;
    if (mode == ModeCategories) {
        for (const QCheckBox *box : m_categories) {
            if (box->isChecked()) {
                scope.tables += box->property("tables").toStringList();
            }
        }
        if (scope.tables.isEmpty()) {
            Style::showResult(m_result, false, tr("至少勾选一个类别"));
            return;
        }
    } else if (mode == ModeSite) {
        if (m_site->currentIndex() < 0) {
            Style::showResult(m_result, false, tr("库里没有厂站"));
            return;
        }
        scope.kind = PackageScopeKind::Site;
        scope.siteId = m_site->currentData().toLongLong();
        scope.includeCommon = m_common->isChecked();
    } else if (mode == ModeTemplate) {
        scope.kind = PackageScopeKind::Template;
    }
    const QString table = m_table->currentData().toString();
    const QString note = m_note->text().trimmed();
    QString error;
    ArchiveSummary summary;
    bool ok = false;
    QPointer<ExportPanel> self(this);
    {
        OperationGuard guard(this);
        ScopedArchiveDb opDb(m_database, &error);
        if (opDb.database() != nullptr) {
            if (mode == ModeTable) {
                ok = exportTableCsv(opDb.database(), table, path, &summary, &error);
            } else {
                ArchiveRunner runner(this, tr("正在导出"));
                if (!self.isNull()) {
                    m_activeRunner = &runner;
                }
                ok = exportPackage(opDb.database(), path, scope, note, &runner, &summary, &error);
                if (!self.isNull()) {
                    m_activeRunner = nullptr;
                }
            }
        }
    }
    if (self.isNull()) {
        return;
    }
    Style::showResult(m_result, ok,
                             ok ? tr("已导出 %1 项内容、%2 行到 %3").arg(summary.tables).arg(summary.rows).arg(path)
                                : tr("导出失败：%1").arg(error));
}

}  // namespace dbmaint
}  // namespace arp
