#include "export_panel.h"

#include "archive_runner.h"
#include "arp/db/database.h"
#include "arp/dbmaint/package_service.h"
#include "arp/dbmaint/table_titles.h"
#include "dbmaint_style.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace arp {
namespace dbmaint {

ExportPanel::ExportPanel(QWidget *parent)
    : QWidget(parent), m_database(nullptr), m_busy(false) {
    QVBoxLayout *layout = DbMaintStyle::page(this);
    layout->addWidget(DbMaintStyle::title(tr("配置库导出"), this));
    layout->addWidget(DbMaintStyle::hint(
        tr("数据包带上所选范围的全部内容（含画面、模板等文件内容），用来在系统之间搬配置；"
           "单表表格文件可以在表格软件里编辑后再导入。"),
        this));
    m_state = DbMaintStyle::hint(QString(), this);
    layout->addWidget(m_state);

    // 网格而不用 QFormLayout：Qt 5 的 QFormLayout 里藏起来的行还占着行距，换方式时会留下空当。
    QGridLayout *form = new QGridLayout();
    DbMaintStyle::polish(form);
    form->setHorizontalSpacing(DbMaintStyle::gap() * 3);
    form->setColumnStretch(1, 1);
    const auto addRow = [form](QLabel *caption, QWidget *field, bool grow) {
        const int row = form->rowCount();
        form->addWidget(caption, row, 0, Qt::AlignLeft | Qt::AlignVCenter);
        form->addWidget(field, row, 1, grow ? Qt::Alignment() : Qt::AlignLeft | Qt::AlignVCenter);
    };
    m_mode = new QComboBox(this);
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
    DbMaintStyle::polish(grid);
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
    DbMaintStyle::polish(siteRows);
    siteRows->addWidget(m_site, 0, Qt::AlignLeft);
    siteRows->addWidget(m_common);
    m_siteCaption = new QLabel(tr("厂站"), this);
    addRow(m_siteCaption, m_siteBox, true);
    QWidget *fileBox = new QWidget(this);
    QHBoxLayout *fileRow = new QHBoxLayout(fileBox);
    DbMaintStyle::polish(fileRow);
    m_path = new QLineEdit(this);
    m_path->setPlaceholderText(tr("导出到的文件"));
    m_browse = DbMaintStyle::button(tr("浏览…"), false, this);
    fileRow->addWidget(m_path, 1);
    fileRow->addWidget(m_browse);
    addRow(new QLabel(tr("文件"), this), fileBox, true);
    m_note = new QLineEdit(this);
    m_note->setPlaceholderText(tr("说明这份数据包的用途，不填写地址或口令"));
    m_noteCaption = new QLabel(tr("备注"), this);
    addRow(m_noteCaption, m_note, true);
    layout->addWidget(DbMaintStyle::column(form, this));

    QHBoxLayout *buttons = new QHBoxLayout();
    DbMaintStyle::polish(buttons);
    m_export = DbMaintStyle::button(tr("导出"), true, this);
    m_export->setObjectName(QStringLiteral("export.run"));
    buttons->addWidget(m_export);
    buttons->addStretch(1);
    layout->addLayout(buttons);
    m_result = DbMaintStyle::result(this);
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

void ExportPanel::updateEnabled() {
    m_export->setEnabled(!m_busy && m_database != nullptr && m_database->isOpen());
    m_browse->setEnabled(!m_busy);
}

void ExportPanel::setDatabase(arp::db::Database *database) {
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
        DbMaintStyle::showResult(m_result, false, error);
        return;
    }
    for (const SiteEntry &site : sites) {
        m_site->addItem(site.name, site.id);
    }
}

void ExportPanel::browse() {
    const bool table = m_mode->currentData().toInt() == ModeTable;
    const QString path = QFileDialog::getSaveFileName(
        this, tr("导出到"), m_path->text(), table ? tr("表格文件 (*.csv)") : tr("数据包 (*.arpdat)"));
    if (!path.isEmpty()) {
        m_path->setText(path);
    }
}

void ExportPanel::runExport() {
    if (m_database == nullptr || !m_database->isOpen()) {
        return;
    }
    const QString path = m_path->text().trimmed();
    if (path.isEmpty()) {
        DbMaintStyle::showResult(m_result, false, tr("先选择导出到的文件"));
        return;
    }
    const int mode = m_mode->currentData().toInt();
    QString error;
    ArchiveSummary summary;
    bool ok = false;
    if (mode == ModeTable) {
        ok = exportTableCsv(m_database, m_table->currentData().toString(), path, &summary, &error);
    } else {
        PackageScope scope;
        if (mode == ModeCategories) {
            for (const QCheckBox *box : m_categories) {
                if (box->isChecked()) {
                    scope.tables += box->property("tables").toStringList();
                }
            }
            if (scope.tables.isEmpty()) {
                DbMaintStyle::showResult(m_result, false, tr("至少勾选一个类别"));
                return;
            }
        } else if (mode == ModeSite) {
            if (m_site->currentIndex() < 0) {
                DbMaintStyle::showResult(m_result, false, tr("库里没有厂站"));
                return;
            }
            scope.kind = PackageScopeKind::Site;
            scope.siteId = m_site->currentData().toLongLong();
            scope.includeCommon = m_common->isChecked();
        } else {
            scope.kind = PackageScopeKind::Template;
        }
        ArchiveRunner runner(this, tr("正在导出"));
        ok = exportPackage(m_database, path, scope, m_note->text().trimmed(), &runner, &summary, &error);
    }
    DbMaintStyle::showResult(m_result, ok,
                             ok ? tr("已导出 %1 项内容、%2 行到 %3").arg(summary.tables).arg(summary.rows).arg(path)
                                : tr("导出失败：%1").arg(error));
}

}  // namespace dbmaint
}  // namespace arp
