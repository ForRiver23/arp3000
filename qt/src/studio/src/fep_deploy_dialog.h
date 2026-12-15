#ifndef ARP_STUDIO_FEP_DEPLOY_DIALOG_H
#define ARP_STUDIO_FEP_DEPLOY_DIALOG_H

#include "arp/studio/export.h"

#include <QDialog>
#include <QString>
#include <QVector>

class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;

namespace arp {
namespace studio {

class StudioContext;

// 组态工具显式人工下发/导出/回滚分离前置配置包（.arpfep）对话框：
//   - 仅由运维人员从「工具 -> 下发前置配置…」主动打开并确认执行，绝不在配置库保存时自动下发；
//   - 通过同目录命令行工具 arp_fep_deploy 完成离线导出、在线状态查询、显式热下发与一键回滚，
//     避免 arp_studio_core 与 arp_fep_core 循环依赖。
class ARP_STUDIO_CORE_EXPORT FepDeployDialog : public QDialog {
    Q_OBJECT

public:
    explicit FepDeployDialog(StudioContext *context, QWidget *parent = nullptr);

    // 当前会话是否具备下发/回滚前置配置权限（需已登录且为维护角色）。
    bool canDeploy(QString *reason = nullptr) const;
    bool pushSelected(QString *error = nullptr);
    bool rollbackSelected(QString *error = nullptr);
    QString outputText() const;

private slots:
    void onRefreshStatus();
    void onExportBundle();
    void onPushSelected();
    void onRollbackSelected();
    void updateActionPermissions();

private:
    struct NodeEntry {
        qint64 nodeAliaId;
        QString nodeName;
        QString nodeAliaName;
        QString addressA;
        QString addressB;
        bool onlineA;
        bool onlineB;
        qint64 activeVersion;
        QString activeSha256;
        int portCount;
        int forwardCount;

        NodeEntry()
            : nodeAliaId(0)
            , nodeName()
            , nodeAliaName()
            , addressA()
            , addressB()
            , onlineA(false)
            , onlineB(false)
            , activeVersion(0)
            , activeSha256()
            , portCount(0)
            , forwardCount(0)
        {
        }
    };

    bool ensureDeployPermission(QString *error, bool showDialog);
    void loadNodesFromDatabase();
    void rebuildTable();
    qint64 selectedNodeAliaId() const;
    QString findDeployTool() const;
    bool writeTempDbIni(const QString &iniPath, QString *error) const;
    bool runDeployTool(const QStringList &args, QByteArray *stdOut, QString *error) const;
    void appendOutput(const QString &line);

    StudioContext *m_context;
    QVector<NodeEntry> m_nodes;
    QLineEdit *m_instanceEdit;
    QLineEdit *m_noteEdit;
    QTableWidget *m_table;
    QPushButton *m_refreshBtn;
    QPushButton *m_exportBtn;
    QPushButton *m_pushBtn;
    QPushButton *m_rollbackBtn;
    QPlainTextEdit *m_output;
};

}  // namespace studio
}  // namespace arp

#endif  // ARP_STUDIO_FEP_DEPLOY_DIALOG_H
