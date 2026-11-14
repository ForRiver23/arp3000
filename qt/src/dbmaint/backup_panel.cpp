#include "backup_panel.h"

#include "archive_runner.h"
#include "arp/db/database.h"
#include "arp/dbmaint/backup_service.h"
#include "arp/dbmaint/table_catalog.h"
#include "dbmaint_style.h"

#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QTableWidget>
#include <QVBoxLayout>

namespace arp {
namespace dbmaint {

namespace {

const char kDirKey[] = "dbmaint/backupDirectory";

QTableWidgetItem *cell(const QString &text) {
    QTableWidgetItem *item = new QTableWidgetItem(text);
    item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    return item;
}

QString rememberedDirectory() {
    return QSettings().value(QLatin1String(kDirKey)).toString();
}

}  // namespace

BackupPanel::BackupPanel(QWidget *parent)
    : QWidget(parent), m_database(nullptr), m_busy(false) {
    QVBoxLayout *layout = new QVBoxLayout(this);
    DbMaintStyle::polish(layout);
    layout->addWidget(DbMaintStyle::title(tr("备份恢复"), this));
    layout->addWidget(DbMaintStyle::hint(
        tr("备份保存成一个文件，可以恢复到其他类型的数据库。恢复会覆盖范围内的全部数据，恢复前会自动把当前库"
           "再备份一次；建议先停止采集和监控程序再恢复，恢复后备用服务器会重新同步。"),
        this));
    m_state = DbMaintStyle::hint(QString(), this);
    layout->addWidget(m_state);

    QFormLayout *form = new QFormLayout();
    DbMaintStyle::polish(form);
    form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    QHBoxLayout *dirRow = new QHBoxLayout();
    DbMaintStyle::polish(dirRow);
    m_dir = new QLineEdit(rememberedDirectory(), this);
    m_dir->setPlaceholderText(tr("存放备份文件的目录"));
    m_browse = DbMaintStyle::button(tr("浏览"), false, this);
    dirRow->addWidget(m_dir, 1);
    dirRow->addWidget(m_browse);
    form->addRow(tr("备份目录"), dirRow);
    m_scope = new QComboBox(this);
    m_scope->addItem(tr("仅配置"), static_cast<int>(BackupScope::ConfigOnly));
    m_scope->addItem(tr("配置和历史"), static_cast<int>(BackupScope::ConfigAndHistory));
    form->addRow(tr("范围"), m_scope);
    m_note = new QLineEdit(this);
    m_note->setPlaceholderText(tr("说明这次备份，不填写地址或口令"));
    form->addRow(tr("备注"), m_note);
    layout->addLayout(form);
    QHBoxLayout *backupRow = new QHBoxLayout();
    DbMaintStyle::polish(backupRow);
    m_backup = DbMaintStyle::button(tr("备份"), true, this);
    m_backup->setObjectName(QStringLiteral("backup.run"));
    backupRow->addWidget(m_backup);
    backupRow->addStretch(1);
    layout->addLayout(backupRow);

    m_files = new QTableWidget(0, 7, this);
    m_files->setHorizontalHeaderLabels(QStringList() << tr("时间") << tr("范围") << tr("数据库类型") << tr("内容")
                                                     << tr("行数") << tr("备注") << tr("文件"));
    m_files->verticalHeader()->setVisible(false);
    m_files->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_files->setSelectionMode(QAbstractItemView::SingleSelection);
    m_files->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_files->horizontalHeader()->setStretchLastSection(true);
    layout->addWidget(m_files, 1);
    QHBoxLayout *fileButtons = new QHBoxLayout();
    DbMaintStyle::polish(fileButtons);
    m_refresh = DbMaintStyle::button(tr("刷新"), false, this);
    m_verify = DbMaintStyle::button(tr("校验"), false, this);
    m_restore = DbMaintStyle::button(tr("恢复"), true, this);
    fileButtons->addWidget(m_refresh);
    fileButtons->addWidget(m_verify);
    fileButtons->addWidget(m_restore);
    fileButtons->addStretch(1);
    layout->addLayout(fileButtons);
    m_result = DbMaintStyle::result(this);
    layout->addWidget(m_result);

    connect(m_browse, &QPushButton::clicked, this, [this]() { browse(); });
    connect(m_dir, &QLineEdit::editingFinished, this, [this]() { refresh(); });
    connect(m_backup, &QPushButton::clicked, this, [this]() { runBackup(); });
    connect(m_refresh, &QPushButton::clicked, this, [this]() { refresh(); });
    connect(m_verify, &QPushButton::clicked, this, [this]() { runVerify(); });
    connect(m_restore, &QPushButton::clicked, this, [this]() { runRestore(); });
    setDatabase(nullptr);
}

void BackupPanel::setBusy(bool busy) {
    m_busy = busy;
    updateEnabled();
}

void BackupPanel::updateEnabled() {
    const bool ready = !m_busy && m_database != nullptr && m_database->isOpen();
    m_backup->setEnabled(ready);
    m_restore->setEnabled(ready);
    m_browse->setEnabled(!m_busy);
    m_refresh->setEnabled(!m_busy);
    m_verify->setEnabled(!m_busy);
}

void BackupPanel::setDatabase(arp::db::Database *database) {
    m_database = database;
    const bool ready = database != nullptr && database->isOpen();
    m_state->setText(ready ? QString() : tr("连接配置库后才能备份和恢复，备份文件仍可以列出和校验。"));
    m_state->setVisible(!ready);
    updateEnabled();
    refresh();
}

void BackupPanel::browse() {
    const QString dir = QFileDialog::getExistingDirectory(this, tr("选择备份目录"), m_dir->text());
    if (!dir.isEmpty()) {
        m_dir->setText(dir);
        refresh();
    }
}

/* 列出目录里的备份文件（读每个文件的清单，不解压数据），新的在前。 */
void BackupPanel::refresh() {
    m_files->setRowCount(0);
    const QString dir = m_dir->text().trimmed();
    if (dir.isEmpty() || !QFileInfo(dir).isDir()) {
        return;
    }
    QSettings().setValue(QLatin1String(kDirKey), dir);
    const QFileInfoList files = QDir(dir).entryInfoList(QStringList() << QStringLiteral("*.arpbak"), QDir::Files,
                                                        QDir::Time);
    for (const QFileInfo &file : files) {
        ArchiveManifest manifest;
        QString error;
        const int row = m_files->rowCount();
        m_files->insertRow(row);
        if (!inspectArchive(file.absoluteFilePath(), &manifest, &error)) {
            m_files->setItem(row, 0, cell(file.lastModified().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))));
            m_files->setItem(row, 5, cell(tr("文件无法读取：%1").arg(error)));
        } else {
            const bool all = manifest.scope.value(QStringLiteral("kind")).toString() == QLatin1String("all");
            m_files->setItem(row, 0, cell(manifest.created.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))));
            m_files->setItem(row, 1, cell(all ? tr("配置和历史") : tr("仅配置")));
            m_files->setItem(row, 2, cell(manifest.sourceDriver));
            m_files->setItem(row, 3, cell(tr("%1 项").arg(manifest.tables.size())));
            m_files->setItem(row, 4, cell(QString::number(manifest.totalRows())));
            m_files->setItem(row, 5, cell(manifest.schemaVersion == catalogSchemaVersion()
                                              ? manifest.note
                                              : tr("库结构与本程序不同，不能恢复")));
        }
        QTableWidgetItem *name = cell(file.fileName());
        name->setData(Qt::UserRole, file.absoluteFilePath());
        m_files->setItem(row, 6, name);
    }
}

QString BackupPanel::selectedFile() const {
    const int row = m_files->currentRow();
    QTableWidgetItem *item = row < 0 ? nullptr : m_files->item(row, 6);
    return item == nullptr ? QString() : item->data(Qt::UserRole).toString();
}

void BackupPanel::runBackup() {
    const QString dir = m_dir->text().trimmed();
    if (m_database == nullptr || dir.isEmpty() || !QFileInfo(dir).isDir()) {
        DbMaintStyle::showResult(m_result, false, tr("先选择一个存在的备份目录"));
        return;
    }
    BackupOptions options;
    options.scope = static_cast<BackupScope>(m_scope->currentData().toInt());
    options.note = m_note->text().trimmed();
    const QString path = QDir(dir).filePath(defaultBackupFileName(*m_database, QDateTime::currentDateTime()));
    QString error;
    ArchiveSummary summary;
    bool ok = false;
    {
        ArchiveRunner runner(this, tr("正在备份"));
        ok = backupDatabase(m_database, path, options, &runner, &summary, &error);
    }
    refresh();
    DbMaintStyle::showResult(m_result, ok,
                             ok ? tr("已备份 %1 项内容、%2 行到 %3").arg(summary.tables).arg(summary.rows).arg(path)
                                : tr("备份失败：%1").arg(error));
}

void BackupPanel::runVerify() {
    const QString path = selectedFile();
    if (path.isEmpty()) {
        DbMaintStyle::showResult(m_result, false, tr("先在列表里选一个备份文件"));
        return;
    }
    QString error;
    bool ok = false;
    {
        ArchiveRunner runner(this, tr("正在校验"));
        ok = verifyArchive(path, &runner, &error);
    }
    DbMaintStyle::showResult(m_result, ok, ok ? tr("校验通过：%1").arg(path) : tr("校验不通过：%1").arg(error));
}

void BackupPanel::runRestore() {
    const QString path = selectedFile();
    if (m_database == nullptr || path.isEmpty()) {
        DbMaintStyle::showResult(m_result, false, tr("先在列表里选一个备份文件"));
        return;
    }
    QMessageBox box(QMessageBox::Warning, tr("确认恢复"),
                    tr("用 %1 恢复当前库：范围内的全部数据会被替换。恢复前先把当前库自动备份到备份目录；"
                       "建议先停止采集和监控程序。")
                        .arg(QFileInfo(path).fileName()),
                    QMessageBox::Yes | QMessageBox::No, this);
    box.setButtonText(QMessageBox::Yes, tr("恢复"));
    box.setButtonText(QMessageBox::No, tr("取消"));
    box.setDefaultButton(QMessageBox::No);
    if (box.exec() != QMessageBox::Yes) {
        return;
    }
    RestoreOptions options;
    QString safety = defaultBackupFileName(*m_database, QDateTime::currentDateTime());
    safety.insert(safety.lastIndexOf(QLatin1Char('.')), tr("-恢复前"));
    options.safetyBackupPath = QDir(QFileInfo(path).absolutePath()).filePath(safety);
    QString error;
    ArchiveSummary summary;
    bool ok = false;
    {
        ArchiveRunner runner(this, tr("正在恢复"));
        ok = restoreDatabase(m_database, path, options, &runner, &summary, &error);
    }
    refresh();
    DbMaintStyle::showResult(m_result, ok,
                             ok ? tr("已恢复 %1 项内容、%2 行；恢复前的库已备份到 %3")
                                      .arg(summary.tables)
                                      .arg(summary.rows)
                                      .arg(summary.safetyBackupPath)
                                : tr("恢复失败，库保持原样：%1").arg(error));
}

}  // namespace dbmaint
}  // namespace arp
