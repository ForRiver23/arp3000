#include "fep_deploy_dialog.h"

#include "arp/db/database.h"
#include "arp/studio/studio_context.h"
#include "studio_ui.h"

#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTemporaryDir>
#include <QVBoxLayout>

namespace arp {
namespace studio {

FepDeployDialog::FepDeployDialog(StudioContext *context, QWidget *parent)
    : QDialog(parent)
    , m_context(context)
    , m_nodes()
    , m_instanceEdit(new QLineEdit(QStringLiteral("main"), this))
    , m_noteEdit(new QLineEdit(this))
    , m_table(new QTableWidget(0, 7, this))
    , m_refreshBtn(new QPushButton(StudioUi::tr("刷新在线前置"), this))
    , m_exportBtn(new QPushButton(StudioUi::tr("导出离线配置包(.arpfep)…"), this))
    , m_pushBtn(new QPushButton(StudioUi::tr("显式下发到选中前置"), this))
    , m_rollbackBtn(new QPushButton(StudioUi::tr("回滚选中前置"), this))
    , m_output(new QPlainTextEdit(this))
{
    setWindowTitle(StudioUi::tr("分离前置配置包下发与回滚"));
    resize(860, 560);

    QVBoxLayout *root = new QVBoxLayout(this);

    QFormLayout *topForm = new QFormLayout;
    m_noteEdit->setPlaceholderText(StudioUi::tr("可选：本次下发或导出备注说明"));
    topForm->addRow(StudioUi::tr("中心实时库实例名："), m_instanceEdit);
    topForm->addRow(StudioUi::tr("发布说明："), m_noteEdit);
    root->addLayout(topForm);

    m_table->setHorizontalHeaderLabels(
        QStringList() << StudioUi::tr("节点号(NODEALIAID)") << StudioUi::tr("节点名称")
                      << StudioUi::tr("A网/B网状态") << StudioUi::tr("当前配置版本")
                      << StudioUi::tr("生效SHA-256") << StudioUi::tr("端口/转发")
                      << StudioUi::tr("组态A/B网地址"));
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setAlternatingRowColors(true);
    m_table->verticalHeader()->setVisible(false);
    m_table->horizontalHeader()->setStretchLastSection(true);
    root->addWidget(m_table, 2);

    m_refreshBtn->setObjectName(QStringLiteral("fepDeploy.refresh"));
    m_exportBtn->setObjectName(QStringLiteral("fepDeploy.export"));
    m_pushBtn->setObjectName(QStringLiteral("fepDeploy.push"));
    m_rollbackBtn->setObjectName(QStringLiteral("fepDeploy.rollback"));

    QHBoxLayout *actions = new QHBoxLayout;
    actions->addWidget(m_refreshBtn);
    actions->addWidget(m_exportBtn);
    actions->addWidget(m_pushBtn);
    actions->addWidget(m_rollbackBtn);
    actions->addStretch(1);
    root->addLayout(actions);

    m_output->setReadOnly(true);
    root->addWidget(m_output, 1);

    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);

    connect(m_refreshBtn, &QPushButton::clicked, this, &FepDeployDialog::onRefreshStatus);
    connect(m_exportBtn, &QPushButton::clicked, this, &FepDeployDialog::onExportBundle);
    connect(m_pushBtn, &QPushButton::clicked, this, &FepDeployDialog::onPushSelected);
    connect(m_rollbackBtn, &QPushButton::clicked, this, &FepDeployDialog::onRollbackSelected);
    if (m_context != nullptr) {
        connect(m_context, &StudioContext::sessionChanged, this,
                &FepDeployDialog::updateActionPermissions);
    }

    updateActionPermissions();
    loadNodesFromDatabase();
    rebuildTable();
    onRefreshStatus();
}

bool FepDeployDialog::canDeploy(QString *reason) const
{
    if (m_context == nullptr || !m_context->session().isLoggedIn()) {
        if (reason != nullptr) {
            *reason = StudioUi::tr("未登录，禁止下发、导出或回滚前置配置；请先使用维护账户登录");
        }
        return false;
    }
    if (!m_context->canEdit()) {
        if (reason != nullptr) {
            *reason = StudioUi::tr("当前账号（%1）没有维护权限，禁止下发、导出或回滚前置配置")
                          .arg(m_context->session().userName());
        }
        return false;
    }
    return true;
}

bool FepDeployDialog::ensureDeployPermission(QString *error, bool showDialog)
{
    QString reason;
    if (canDeploy(&reason)) {
        return true;
    }
    if (error != nullptr) {
        *error = reason;
    }
    appendOutput(reason);
    if (m_context != nullptr) {
        m_context->report(MessageLevel::Warning, StudioUi::tr("前置下发"), reason);
    }
    if (showDialog) {
        QMessageBox::warning(this, windowTitle(), reason);
    }
    return false;
}

void FepDeployDialog::updateActionPermissions()
{
    const bool allowed = canDeploy();
    m_exportBtn->setEnabled(allowed);
    m_pushBtn->setEnabled(allowed);
    m_rollbackBtn->setEnabled(allowed);
}

QString FepDeployDialog::outputText() const
{
    return m_output->toPlainText();
}

void FepDeployDialog::loadNodesFromDatabase()
{
    m_nodes.clear();
    arp::db::Database *db = (m_context != nullptr) ? m_context->database() : nullptr;
    if (db == nullptr || !db->isOpen()) {
        appendOutput(StudioUi::tr("当前未连接真实配置库，无法读取 RTNODEINFO 节点清单。"));
        return;
    }

    QList<DbRow> rows;
    QString err;
    if (!db->queryRows(
            QStringLiteral("SELECT \"NODEALIAID\", \"NODENAME\", \"NODEALIANAME\", \"NODEIP1\", "
                           "\"NODEIP2\" FROM \"RTNODEINFO\" ORDER BY \"NODEALIAID\", \"NODEID\""),
            QList<DbParam>(), &rows, &err)) {
        appendOutput(StudioUi::tr("读取节点表 RTNODEINFO 失败：%1").arg(err));
        return;
    }

    QHash<qint64, int> indexByAlia;
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow &row = rows.at(i);
        if (row.size() < 5 || row.at(0).isNull()) {
            continue;
        }
        const qint64 alia = row.at(0).toInteger(0);
        if (alia <= 0 || indexByAlia.contains(alia)) {
            continue;
        }
        NodeEntry e;
        e.nodeAliaId = alia;
        e.nodeName = row.at(1).isNull() ? QString() : row.at(1).text().trimmed();
        e.nodeAliaName = row.at(2).isNull() ? QString() : row.at(2).text().trimmed();
        e.addressA = row.at(3).isNull() ? QString() : row.at(3).text().trimmed();
        e.addressB = row.at(4).isNull() ? QString() : row.at(4).text().trimmed();
        indexByAlia.insert(alia, m_nodes.size());
        m_nodes.append(e);
    }
}

void FepDeployDialog::rebuildTable()
{
    m_table->setRowCount(m_nodes.size());
    for (int i = 0; i < m_nodes.size(); ++i) {
        const NodeEntry &n = m_nodes.at(i);
        const QString displayName =
            n.nodeAliaName.isEmpty()
                ? n.nodeName
                : (n.nodeName.isEmpty() ? n.nodeAliaName
                                        : QStringLiteral("%1 (%2)").arg(n.nodeAliaName, n.nodeName));
        const QString linkState =
            QStringLiteral("A:%1 / B:%2")
                .arg(n.onlineA ? StudioUi::tr("在线") : StudioUi::tr("离线"),
                     n.onlineB ? StudioUi::tr("在线") : StudioUi::tr("离线"));
        const QString verStr =
            (n.onlineA || n.onlineB) ? QString::number(n.activeVersion) : QStringLiteral("—");
        const QString shaStr =
            n.activeSha256.isEmpty() ? QStringLiteral("—") : n.activeSha256.left(16);
        const QString cntStr =
            (n.onlineA || n.onlineB)
                ? QStringLiteral("%1 / %2").arg(n.portCount).arg(n.forwardCount)
                : QStringLiteral("—");
        const QString addrStr =
            n.addressB.isEmpty() ? n.addressA
                                 : QStringLiteral("%1 / %2").arg(n.addressA, n.addressB);

        const QStringList cols = QStringList() << QString::number(n.nodeAliaId) << displayName
                                               << linkState << verStr << shaStr << cntStr
                                               << addrStr;
        for (int c = 0; c < cols.size(); ++c) {
            QTableWidgetItem *item = new QTableWidgetItem(cols.at(c));
            item->setToolTip(cols.at(c));
            m_table->setItem(i, c, item);
        }
    }
    m_table->resizeColumnsToContents();
    if (m_nodes.size() > 0 && m_table->currentRow() < 0) {
        m_table->selectRow(0);
    }
}

qint64 FepDeployDialog::selectedNodeAliaId() const
{
    const int row = m_table->currentRow();
    if (row < 0 || row >= m_nodes.size()) {
        return 0;
    }
    return m_nodes.at(row).nodeAliaId;
}

QString FepDeployDialog::findDeployTool() const
{
    const QString appDir = QCoreApplication::applicationDirPath();
#if defined(Q_OS_WIN)
    const QString exeName = QStringLiteral("arp_fep_deploy.exe");
#else
    const QString exeName = QStringLiteral("arp_fep_deploy");
#endif
    const QString sibling = QDir(appDir).filePath(exeName);
    if (QFileInfo::exists(sibling)) {
        return sibling;
    }
    return exeName;
}

bool FepDeployDialog::writeTempDbIni(const QString &iniPath, QString *error) const
{
    arp::db::Database *db = (m_context != nullptr) ? m_context->database() : nullptr;
    if (db == nullptr || !db->isOpen()) {
        if (error != nullptr) {
            *error = StudioUi::tr("当前未连接配置库");
        }
        return false;
    }
    QFile f(iniPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error != nullptr) {
            *error = StudioUi::tr("创建临时连接配置失败：%1").arg(f.errorString());
        }
        return false;
    }
    QString text = QStringLiteral("driver=%1\nlibrary=%2\nhost=%3\nport=%4\ndatabase=%5\nuser=%6\n")
                       .arg(db->driver(), db->libraryPath(), db->host())
                       .arg(db->port())
                       .arg(db->databaseName(), db->user());
    if (!db->passwordEnv().isEmpty()) {
        text += QStringLiteral("password_env=%1\n").arg(db->passwordEnv());
    }
    if (f.write(text.toUtf8()) <= 0) {
        if (error != nullptr) {
            *error = StudioUi::tr("写入临时连接配置失败：%1").arg(f.errorString());
        }
        return false;
    }
    return true;
}

bool FepDeployDialog::runDeployTool(const QStringList &args, QByteArray *stdOut,
                                    QString *error) const
{
    QProcess proc;
    proc.start(findDeployTool(), args);
    if (!proc.waitForStarted(5000)) {
        if (error != nullptr) {
            *error = StudioUi::tr("无法启动前置下发工具 arp_fep_deploy：%1").arg(proc.errorString());
        }
        return false;
    }
    if (!proc.waitForFinished(20000)) {
        proc.kill();
        proc.waitForFinished(2000);
        if (error != nullptr) {
            *error = StudioUi::tr("前置下发工具执行超时");
        }
        return false;
    }
    const QByteArray out = proc.readAllStandardOutput();
    const QByteArray errOut = proc.readAllStandardError();
    if (stdOut != nullptr) {
        *stdOut = out;
    }
    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        if (error != nullptr) {
            const QString msg = QString::fromUtf8(errOut).trimmed();
            *error = msg.isEmpty() ? QString::fromUtf8(out).trimmed() : msg;
        }
        return false;
    }
    return true;
}

void FepDeployDialog::appendOutput(const QString &line)
{
    m_output->appendPlainText(line);
}

void FepDeployDialog::onRefreshStatus()
{
    const QString instance = m_instanceEdit->text().trimmed();
    if (instance.isEmpty()) {
        appendOutput(StudioUi::tr("请先填写中心实时库实例名。"));
        return;
    }

    for (int i = 0; i < m_nodes.size(); ++i) {
        m_nodes[i].onlineA = false;
        m_nodes[i].onlineB = false;
        m_nodes[i].activeVersion = 0;
        m_nodes[i].activeSha256.clear();
        m_nodes[i].portCount = 0;
        m_nodes[i].forwardCount = 0;
    }

    QByteArray out;
    QString err;
    if (!runDeployTool(QStringList() << QStringLiteral("--status")
                                     << QStringLiteral("--instance") << instance
                                     << QStringLiteral("--json"),
                       &out, &err)) {
        rebuildTable();
        appendOutput(StudioUi::tr("查询在线前置未成功（如仅需离线导出可忽略）：%1").arg(err));
        return;
    }

    const QJsonDocument doc = QJsonDocument::fromJson(out);
    const QJsonArray peers = doc.object().value(QStringLiteral("peers")).toArray();
    for (int p = 0; p < peers.size(); ++p) {
        const QJsonObject o = peers.at(p).toObject();
        const qint64 alia = static_cast<qint64>(o.value(QStringLiteral("nodeAliaId")).toDouble(0.0));
        int idx = -1;
        for (int i = 0; i < m_nodes.size(); ++i) {
            if (m_nodes.at(i).nodeAliaId == alia) {
                idx = i;
                break;
            }
        }
        if (idx < 0) {
            NodeEntry extra;
            extra.nodeAliaId = alia;
            extra.nodeName = o.value(QStringLiteral("nodeName")).toString();
            idx = m_nodes.size();
            m_nodes.append(extra);
        }
        m_nodes[idx].onlineA = o.value(QStringLiteral("planeAUp")).toBool(false);
        m_nodes[idx].onlineB = o.value(QStringLiteral("planeBUp")).toBool(false);
        m_nodes[idx].activeVersion =
            static_cast<qint64>(o.value(QStringLiteral("dbConfigVersion")).toDouble(0.0));
        m_nodes[idx].activeSha256 = o.value(QStringLiteral("bundleSha256")).toString();
        m_nodes[idx].portCount = o.value(QStringLiteral("portCount")).toInt(0);
        m_nodes[idx].forwardCount = o.value(QStringLiteral("forwardCount")).toInt(0);
    }
    rebuildTable();
    appendOutput(StudioUi::tr("已刷新在线前置状态：在线 %1 台。").arg(peers.size()));
}

void FepDeployDialog::onExportBundle()
{
    const bool interactive = isVisible() && !testAttribute(Qt::WA_DontShowOnScreen);
    if (!ensureDeployPermission(nullptr, interactive)) {
        return;
    }
    const qint64 nodeId = selectedNodeAliaId();
    if (nodeId <= 0) {
        QMessageBox::warning(this, windowTitle(), StudioUi::tr("请先在列表中选择一个前置节点。"));
        return;
    }
    const QString outPath = QFileDialog::getSaveFileName(
        this, StudioUi::tr("导出离线前置配置包"),
        QStringLiteral("fep_node_%1.arpfep").arg(nodeId),
        StudioUi::tr("前置压缩配置包 (*.arpfep)"));
    if (outPath.isEmpty()) {
        return;
    }

    QTemporaryDir tmpDir;
    const QString iniPath = tmpDir.filePath(QStringLiteral("studio_fep_db.ini"));
    QString err;
    if (!writeTempDbIni(iniPath, &err)) {
        QMessageBox::warning(this, windowTitle(), err);
        return;
    }

    const QString publisher =
        (m_context != nullptr) ? m_context->session().userName() : QString();
    QStringList args;
    args << QStringLiteral("--export") << QStringLiteral("--db") << iniPath
         << QStringLiteral("--node-alia") << QString::number(nodeId)
         << QStringLiteral("--out") << outPath << QStringLiteral("--json");
    if (!publisher.isEmpty()) {
        args << QStringLiteral("--publisher") << publisher;
    }
    if (!m_noteEdit->text().trimmed().isEmpty()) {
        args << QStringLiteral("--note") << m_noteEdit->text().trimmed();
    }

    QByteArray out;
    if (!runDeployTool(args, &out, &err)) {
        appendOutput(StudioUi::tr("导出离线包失败：%1").arg(err));
        QMessageBox::critical(this, windowTitle(), err);
        return;
    }

    const QJsonObject obj = QJsonDocument::fromJson(out).object();
    const QString msg = StudioUi::tr("已导出节点 %1 离线包：%2（版本 %3，SHA256=%4）")
                            .arg(nodeId)
                            .arg(outPath)
                            .arg(static_cast<qint64>(
                                obj.value(QStringLiteral("dbConfigVersion")).toDouble(0.0)))
                            .arg(obj.value(QStringLiteral("sha256")).toString().left(16));
    appendOutput(msg);
    if (m_context != nullptr) {
        m_context->report(MessageLevel::Info, StudioUi::tr("前置下发"), msg);
    }
}

void FepDeployDialog::onPushSelected()
{
    pushSelected(nullptr);
}

bool FepDeployDialog::pushSelected(QString *error)
{
    const bool interactive = isVisible() && !testAttribute(Qt::WA_DontShowOnScreen);
    if (!ensureDeployPermission(error, interactive)) {
        return false;
    }
    const qint64 nodeId = selectedNodeAliaId();
    const QString instance = m_instanceEdit->text().trimmed();
    if (nodeId <= 0 || instance.isEmpty()) {
        const QString msg = StudioUi::tr("请先选择目标前置节点并填写中心实时库实例名。");
        if (error != nullptr) {
            *error = msg;
        }
        if (interactive) {
            QMessageBox::warning(this, windowTitle(), msg);
        }
        return false;
    }
    if (interactive &&
        QMessageBox::question(
            this, windowTitle(),
            StudioUi::tr("确认将当前配置库显式下发到前置节点 %1，并触发前置无重启热重载？")
                .arg(nodeId),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
        return false;
    }
    if (!ensureDeployPermission(error, interactive)) {
        return false;
    }

    QTemporaryDir tmpDir;
    const QString iniPath = tmpDir.filePath(QStringLiteral("studio_fep_db.ini"));
    QString err;
    if (!writeTempDbIni(iniPath, &err)) {
        if (error != nullptr) {
            *error = err;
        }
        if (interactive) {
            QMessageBox::warning(this, windowTitle(), err);
        }
        return false;
    }

    const QString publisher =
        (m_context != nullptr) ? m_context->session().userName() : QString();
    QStringList args;
    args << QStringLiteral("--push") << QStringLiteral("--db") << iniPath
         << QStringLiteral("--node-alia") << QString::number(nodeId)
         << QStringLiteral("--instance") << instance << QStringLiteral("--json");
    if (!publisher.isEmpty()) {
        args << QStringLiteral("--publisher") << publisher;
    }
    if (!m_noteEdit->text().trimmed().isEmpty()) {
        args << QStringLiteral("--note") << m_noteEdit->text().trimmed();
    }

    QByteArray out;
    if (!runDeployTool(args, &out, &err)) {
        appendOutput(StudioUi::tr("显式下发节点 %1 失败：%2").arg(nodeId).arg(err));
        if (error != nullptr) {
            *error = err;
        }
        if (interactive) {
            QMessageBox::critical(this, windowTitle(), err);
        }
        return false;
    }

    const QJsonObject obj = QJsonDocument::fromJson(out).object();
    const QString msg = StudioUi::tr("前置节点 %1 显式下发并热重载成功（版本 %2，SHA256=%3）")
                            .arg(nodeId)
                            .arg(static_cast<qint64>(
                                obj.value(QStringLiteral("dbConfigVersion")).toDouble(0.0)))
                            .arg(obj.value(QStringLiteral("bundleSha256")).toString().left(16));
    appendOutput(msg);
    if (m_context != nullptr) {
        m_context->report(MessageLevel::Info, StudioUi::tr("前置下发"), msg);
    }
    onRefreshStatus();
    return true;
}

void FepDeployDialog::onRollbackSelected()
{
    rollbackSelected(nullptr);
}

bool FepDeployDialog::rollbackSelected(QString *error)
{
    const bool interactive = isVisible() && !testAttribute(Qt::WA_DontShowOnScreen);
    if (!ensureDeployPermission(error, interactive)) {
        return false;
    }
    const qint64 nodeId = selectedNodeAliaId();
    const QString instance = m_instanceEdit->text().trimmed();
    if (nodeId <= 0 || instance.isEmpty()) {
        const QString msg = StudioUi::tr("请先选择目标前置节点并填写中心实时库实例名。");
        if (error != nullptr) {
            *error = msg;
        }
        if (interactive) {
            QMessageBox::warning(this, windowTitle(), msg);
        }
        return false;
    }
    if (interactive &&
        QMessageBox::question(
            this, windowTitle(),
            StudioUi::tr("确认将前置节点 %1 回滚至上一版配置包（previous.arpfep）并触发热重载？")
                .arg(nodeId),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
        return false;
    }
    if (!ensureDeployPermission(error, interactive)) {
        return false;
    }

    QByteArray out;
    QString err;
    if (!runDeployTool(QStringList() << QStringLiteral("--rollback")
                                     << QStringLiteral("--node-alia") << QString::number(nodeId)
                                     << QStringLiteral("--instance") << instance
                                     << QStringLiteral("--json"),
                       &out, &err)) {
        appendOutput(StudioUi::tr("回滚前置节点 %1 失败：%2").arg(nodeId).arg(err));
        if (error != nullptr) {
            *error = err;
        }
        if (interactive) {
            QMessageBox::critical(this, windowTitle(), err);
        }
        return false;
    }

    const QJsonObject obj = QJsonDocument::fromJson(out).object();
    const QString msg = StudioUi::tr("前置节点 %1 已回滚至上一版（版本 %2，SHA256=%3）")
                            .arg(nodeId)
                            .arg(static_cast<qint64>(
                                obj.value(QStringLiteral("dbConfigVersion")).toDouble(0.0)))
                            .arg(obj.value(QStringLiteral("bundleSha256")).toString().left(16));
    appendOutput(msg);
    if (m_context != nullptr) {
        m_context->report(MessageLevel::Info, StudioUi::tr("前置下发"), msg);
    }
    onRefreshStatus();
    return true;
}

}  // namespace studio
}  // namespace arp
