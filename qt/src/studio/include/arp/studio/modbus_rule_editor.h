#ifndef ARP_STUDIO_MODBUS_RULE_EDITOR_H
#define ARP_STUDIO_MODBUS_RULE_EDITOR_H

#include "arp/studio/export.h"

#include <QDialog>
#include <QString>
#include <QStringList>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QStandardItemModel;
class QTableView;
class QUndoStack;

namespace arp {
namespace ui {
class StatusLabel;
}

namespace studio {

class RecordBuffer;
class StudioContext;

/*
 * 单条 Modbus 保留参数规则的结构化向导对话框：
 * 支持 YC / YX / YM / YK / YKB / YT / YTB / 校时 八类规则的可视化下拉选择、
 * 11 种遥测/遥脉数据类型、5 种寄存器遥信解析方式、4 种字节序、分帧参数与位域表达式联动生成，
 * 同时支持直接编辑规则表达式并实时校验（arp::protocol::parseModbusModelText）。
 */
class ARP_STUDIO_CORE_EXPORT ModbusRuleEditDialog : public QDialog {
    Q_OBJECT
public:
    explicit ModbusRuleEditDialog(const QString &initialRule = QString(),
                                  QWidget *parent = nullptr);

    QString ruleExpression() const;
    void setRuleExpression(const QString &expr);

    void accept() override;

private slots:
    void onKindChanged();
    void onFormEdited();
    void onExpressionEdited();

private:
    void populateChoicesForKind(const QString &kind);
    QString buildExpressionFromForm() const;
    void loadFormFromExpression(const QString &expr);
    void updatePreview();

    bool m_syncing;
    QComboBox *m_kindCombo;
    QComboBox *m_fcCombo;
    QLineEdit *m_addrEdit;
    QLabel *m_countOrBitLabel;
    QLineEdit *m_countOrBitEdit;
    QLabel *m_devIdxOrTimeLabel;
    QLineEdit *m_devIdxOrTimeEdit;
    QLabel *m_dataTypeLabel;
    QComboBox *m_dataTypeCombo;
    QLabel *m_bitSliceLabel;
    QLineEdit *m_bitSliceEdit;
    QLabel *m_byteOrderLabel;
    QComboBox *m_byteOrderCombo;
    QLabel *m_extra1Label;
    QLineEdit *m_extra1Edit;
    QLabel *m_extra2Label;
    QLineEdit *m_extra2Edit;
    QLineEdit *m_exprEdit;
    QLabel *m_summaryLabel;
    arp::ui::StatusLabel *m_errorLabel;
};

/*
 * 多行批量编辑/XML <param> 粘贴对话框：支持 ';' 或换行分隔及 <param>...</param> 标签自动剥离，
 * 确定前执行整套装置规则交叉校验（含 YK/YKB、YT/YTB 同点号互斥及位域重叠检测）。
 */
class ARP_STUDIO_CORE_EXPORT ModbusBatchTextDialog : public QDialog {
    Q_OBJECT
public:
    explicit ModbusBatchTextDialog(const QStringList &initialRules, QWidget *parent = nullptr);

    QStringList rules() const;
    void accept() override;

private:
    QPlainTextEdit *m_editor;
    arp::ui::StatusLabel *m_errorLabel;
    QStringList m_parsedRules;
};

/*
 * 可复用的 Modbus 保留参数规则表编辑器：
 * 既可挂接在二次设备模板页「保留参数」页签（双向绑定 CFGUNITMODEL 的 RecordBuffer：RES + RESINFO），
 * 也可嵌入装置级「保留参数」弹窗（编辑 RTUNITINFO 的 RESINFO + RES）。
 */
class ARP_STUDIO_CORE_EXPORT ModbusRulesWidget : public QWidget {
    Q_OBJECT
public:
    explicit ModbusRulesWidget(const QString &gridObjectName, QWidget *parent = nullptr);

    void bindRecordBuffer(RecordBuffer *buffer, QUndoStack *undoStack,
                          const QString &primaryColumn, int maxPrimaryBytes,
                          const QString &overflowColumn, int maxOverflowBytes);

    void setRules(const QStringList &rules);
    QStringList rules() const;

    void setEditable(bool editable);
    bool isEditable() const { return m_editable; }

    QTableView *tableView() const { return m_view; }

signals:
    void rulesChanged();

private slots:
    void onAddRule();
    void onEditRule();
    void onMoveUp();
    void onMoveDown();
    void onRemoveRule();
    void onBatchEdit();
    void reloadFromBuffer();
    void updateActionStates();

private:
    bool applyCandidateRules(const QStringList &nextRules);
    void rebuildTable();
    int currentRow() const;

    RecordBuffer *m_buffer;
    QUndoStack *m_undoStack;
    QString m_primaryColumn;
    int m_maxPrimaryBytes;
    QString m_overflowColumn;
    int m_maxOverflowBytes;
    bool m_editable;
    bool m_writingBuffer;
    QStringList m_rules;

    QStandardItemModel *m_model;
    QTableView *m_view;
    QPushButton *m_addBtn;
    QPushButton *m_editBtn;
    QPushButton *m_upBtn;
    QPushButton *m_downBtn;
    QPushButton *m_removeBtn;
    QPushButton *m_batchBtn;
    arp::ui::StatusLabel *m_statusLabel;
};

/*
 * 打开单台二次设备（RTUNITINFO）的「保留参数」配置对话框：
 * - 上方展示所属模板（CFGUNITMODEL）的默认规则，支持一键复制到本装置；
 * - 下方编辑本装置专属覆盖规则（写入 RTUNITINFO.RESINFO 480B + RES 80B；为空时继承模板规则）；
 * - liveUnitBuffer 非空时（如在 UnitPage 内打开）写入该页的 RecordBuffer 并进其撤销栈；
 * - liveUnitBuffer 为空时（如在通讯组态端口页打开）经撤销命令写 StudioStore。
 */
ARP_STUDIO_CORE_EXPORT bool editUnitModbusRulesDialog(StudioContext *context,
                                                      const QString &unitId,
                                                      RecordBuffer *liveUnitBuffer,
                                                      QUndoStack *undoStack,
                                                      bool editable = true,
                                                      QWidget *parent = nullptr);

}  // namespace studio
}  // namespace arp

#endif  // ARP_STUDIO_MODBUS_RULE_EDITOR_H
