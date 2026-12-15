#include "arp/studio/modbus_rule_editor.h"

#include "arp/protocol/modbus_model.h"
#include "arp/studio/record_buffer.h"
#include "arp/studio/schema.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_store.h"
#include "arp/ui/metrics.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/widgets.h"
#include "studio_ui.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFontMetrics>
#include <QFormLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QTabWidget>
#include <QTableView>
#include <QUndoCommand>
#include <QUndoStack>
#include <QVBoxLayout>
#include <QWindow>

#include <memory>

namespace arp {
namespace studio {

namespace {

QString ruleCategoryOf(const QString &ruleLine) {
    const int eq = ruleLine.indexOf(QLatin1Char('='));
    if (eq <= 0) {
        return QString();
    }
    const QString head = ruleLine.left(eq).trimmed().toUpper();
    if (head == QLatin1String("YC") || head == QStringLiteral("遥测")) {
        return QStringLiteral("YC");
    }
    if (head == QLatin1String("YX") || head == QStringLiteral("遥信")) {
        return QStringLiteral("YX");
    }
    if (head == QLatin1String("YM") || head == QStringLiteral("遥脉")) {
        return QStringLiteral("YM");
    }
    if (head == QLatin1String("YK") || head == QStringLiteral("遥控")) {
        return QStringLiteral("YK");
    }
    if (head == QLatin1String("YKB") || head == QStringLiteral("位控")) {
        return QStringLiteral("YKB");
    }
    if (head == QLatin1String("YT") || head == QStringLiteral("遥调")) {
        return QStringLiteral("YT");
    }
    if (head == QLatin1String("YTB")) {
        return QStringLiteral("YTB");
    }
    if (head == QStringLiteral("校时")) {
        return QStringLiteral("校时");
    }
    return head;
}

QString categoryDisplayLabel(const QString &cat) {
    if (cat == QLatin1String("YC")) {
        return StudioUi::tr("YC 遥测");
    }
    if (cat == QLatin1String("YX")) {
        return StudioUi::tr("YX 遥信");
    }
    if (cat == QLatin1String("YM")) {
        return StudioUi::tr("YM 遥脉");
    }
    if (cat == QLatin1String("YK")) {
        return StudioUi::tr("YK 遥控");
    }
    if (cat == QLatin1String("YKB")) {
        return StudioUi::tr("YKB 位控");
    }
    if (cat == QLatin1String("YT")) {
        return StudioUi::tr("YT 遥调");
    }
    if (cat == QLatin1String("YTB")) {
        return StudioUi::tr("YTB 位调");
    }
    if (cat == QStringLiteral("校时")) {
        return StudioUi::tr("校时");
    }
    return cat;
}

void fitDialogSize(QDialog *dialog, int charCols, int charRows) {
    const QFontMetrics fm(dialog->font());
    QSize sz(fm.averageCharWidth() * charCols, fm.height() * charRows);
    const QScreen *screen =
        (dialog->parentWidget() != nullptr && dialog->parentWidget()->window() != nullptr &&
         dialog->parentWidget()->window()->windowHandle() != nullptr)
            ? dialog->parentWidget()->window()->windowHandle()->screen()
            : QGuiApplication::primaryScreen();
    if (screen != nullptr) {
        sz = sz.boundedTo(screen->availableGeometry().size() * 9 / 10);
    }
    dialog->resize(sz);
}

class StoreTwoCellsCommand : public QUndoCommand {
public:
    StoreTwoCellsCommand(StudioStore *store, const QString &table, int row,
                         const QString &col1, const QString &old1, const QString &new1,
                         const QString &col2, const QString &old2, const QString &new2,
                         const QString &title, QUndoCommand *parent = nullptr)
        : QUndoCommand(title, parent),
          m_store(store),
          m_table(table),
          m_pk(store->primaryKeyOf(table, row)),
          m_col1(col1),
          m_old1(old1),
          m_new1(new1),
          m_col2(col2),
          m_old2(old2),
          m_new2(new2) {}

    void undo() override { apply(m_old1, m_old2); }
    void redo() override { apply(m_new1, m_new2); }

private:
    void apply(const QString &v1, const QString &v2) {
        const TableDef *def = findTable(m_table);
        if (def == nullptr || m_store == nullptr) {
            return;
        }
        const int r = m_store->findRow(m_table, def->primaryKey, m_pk);
        if (r < 0) {
            return;
        }
        RecordRow row = m_store->row(m_table, r);
        const int c1 = def->indexOf(m_col1);
        const int c2 = def->indexOf(m_col2);
        if (c1 >= 0) {
            row[c1] = v1;
        }
        if (c2 >= 0) {
            row[c2] = v2;
        }
        m_store->updateRow(m_table, r, row, nullptr);
    }

    StudioStore *m_store;
    QString m_table;
    QString m_pk;
    QString m_col1;
    QString m_old1;
    QString m_new1;
    QString m_col2;
    QString m_old2;
    QString m_new2;
};

}  // namespace

/* ---------------- ModbusRuleEditDialog ---------------- */

ModbusRuleEditDialog::ModbusRuleEditDialog(const QString &initialRule, QWidget *parent)
    : QDialog(parent),
      m_syncing(false),
      m_kindCombo(new QComboBox(this)),
      m_fcCombo(new QComboBox(this)),
      m_addrEdit(new QLineEdit(this)),
      m_countOrBitLabel(new QLabel(StudioUi::tr("数量(十进制)"), this)),
      m_countOrBitEdit(new QLineEdit(this)),
      m_devIdxOrTimeLabel(new QLabel(StudioUi::tr("装置内起始序号"), this)),
      m_devIdxOrTimeEdit(new QLineEdit(this)),
      m_dataTypeLabel(new QLabel(StudioUi::tr("数据解析类型"), this)),
      m_dataTypeCombo(new QComboBox(this)),
      m_bitSliceLabel(new QLabel(StudioUi::tr("A型位段定义"), this)),
      m_bitSliceEdit(new QLineEdit(this)),
      m_byteOrderLabel(new QLabel(StudioUi::tr("寄存器字节序"), this)),
      m_byteOrderCombo(new QComboBox(this)),
      m_extra1Label(new QLabel(StudioUi::tr("符号参数(Hex)"), this)),
      m_extra1Edit(new QLineEdit(this)),
      m_extra2Label(new QLabel(StudioUi::tr("帧分解参数(Hex)"), this)),
      m_extra2Edit(new QLineEdit(this)),
      m_exprEdit(new QLineEdit(this)),
      m_summaryLabel(new arp::ui::WrapLabel(QString(), this)),
      m_errorLabel(new arp::ui::StatusLabel(QString(), this)) {
    setObjectName(QStringLiteral("dialog.modbusRuleEdit"));
    setWindowTitle(initialRule.trimmed().isEmpty() ? StudioUi::tr("新增 Modbus 保留参数规则")
                                                   : StudioUi::tr("编辑 Modbus 保留参数规则"));

    m_kindCombo->setObjectName(QStringLiteral("modbusRuleEdit.kind"));
    m_kindCombo->addItem(StudioUi::tr("YC - 遥测轮询与解码"), QStringLiteral("YC"));
    m_kindCombo->addItem(StudioUi::tr("YX - 遥信轮询与解码"), QStringLiteral("YX"));
    m_kindCombo->addItem(StudioUi::tr("YM - 遥脉轮询与解码"), QStringLiteral("YM"));
    m_kindCombo->addItem(StudioUi::tr("YK - 常规遥控(FC05/FC06)"), QStringLiteral("YK"));
    m_kindCombo->addItem(StudioUi::tr("YKB - 寄存器位/位域遥控(读改写)"), QStringLiteral("YKB"));
    m_kindCombo->addItem(StudioUi::tr("YT - 多类型遥调(FC06/FC16)"), QStringLiteral("YT"));
    m_kindCombo->addItem(StudioUi::tr("YTB - 寄存器位域遥调(读改写)"), QStringLiteral("YTB"));
    m_kindCombo->addItem(StudioUi::tr("校时 - 多寄存器广播/单播对时(FC16)"), QStringLiteral("校时"));

    m_fcCombo->setObjectName(QStringLiteral("modbusRuleEdit.fc"));
    m_addrEdit->setObjectName(QStringLiteral("modbusRuleEdit.addr"));
    m_addrEdit->setPlaceholderText(StudioUi::tr("十六进制，不带0x，如 0000"));
    m_countOrBitEdit->setObjectName(QStringLiteral("modbusRuleEdit.countOrBit"));
    m_devIdxOrTimeEdit->setObjectName(QStringLiteral("modbusRuleEdit.devIdx"));
    m_dataTypeCombo->setObjectName(QStringLiteral("modbusRuleEdit.dataType"));
    m_bitSliceEdit->setObjectName(QStringLiteral("modbusRuleEdit.bitSlice"));
    m_bitSliceEdit->setPlaceholderText(StudioUi::tr("如 A|0:4|4:4 或 A@16|0:4|4:4"));
    m_byteOrderCombo->setObjectName(QStringLiteral("modbusRuleEdit.byteOrder"));
    m_byteOrderCombo->addItem(StudioUi::tr("0 - ABCD（标准大端：高字在前）"), QStringLiteral("0"));
    m_byteOrderCombo->addItem(StudioUi::tr("1 - DCBA（完全反序：低字在前+字内交换）"), QStringLiteral("1"));
    m_byteOrderCombo->addItem(StudioUi::tr("2 - BADC（字内高低字节交换）"), QStringLiteral("2"));
    m_byteOrderCombo->addItem(StudioUi::tr("3 - CDAB（高低字交换：低字在前）"), QStringLiteral("3"));
    m_extra1Edit->setObjectName(QStringLiteral("modbusRuleEdit.extra1"));
    m_extra2Edit->setObjectName(QStringLiteral("modbusRuleEdit.extra2"));
    m_exprEdit->setObjectName(QStringLiteral("modbusRuleEdit.expression"));

    m_errorLabel->setObjectName(QStringLiteral("modbusRuleEdit.error"));
    m_errorLabel->setTone(arp::ui::StatusTone::Alarm);
    m_errorLabel->setWordWrap(true);
    m_errorLabel->hide();

    const int gap = arp::ui::Metrics::gap();
    QGroupBox *guideBox = new QGroupBox(StudioUi::tr("结构化参数向导"), this);
    QFormLayout *form = new QFormLayout(guideBox);
    form->setHorizontalSpacing(gap * 2);
    form->setVerticalSpacing(gap);
    form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    form->addRow(StudioUi::tr("规则类别"), m_kindCombo);
    form->addRow(StudioUi::tr("Modbus 功能码"), m_fcCombo);
    form->addRow(StudioUi::tr("起始寄存器/线圈地址(Hex)"), m_addrEdit);
    form->addRow(m_countOrBitLabel, m_countOrBitEdit);
    form->addRow(m_devIdxOrTimeLabel, m_devIdxOrTimeEdit);
    form->addRow(m_dataTypeLabel, m_dataTypeCombo);
    form->addRow(m_bitSliceLabel, m_bitSliceEdit);
    form->addRow(m_byteOrderLabel, m_byteOrderCombo);
    form->addRow(m_extra1Label, m_extra1Edit);
    form->addRow(m_extra2Label, m_extra2Edit);

    QGroupBox *exprBox = new QGroupBox(StudioUi::tr("保留参数表达式（可直接编辑）"), this);
    QVBoxLayout *exprLayout = new QVBoxLayout(exprBox);
    exprLayout->setSpacing(gap);
    exprLayout->addWidget(m_exprEdit);
    exprLayout->addWidget(m_summaryLabel);

    QDialogButtonBox *buttons = new QDialogButtonBox(this);
    buttons->addButton(StudioUi::tr("确定"), QDialogButtonBox::AcceptRole);
    buttons->addButton(StudioUi::tr("取消"), QDialogButtonBox::RejectRole);
    connect(buttons, SIGNAL(accepted()), this, SLOT(accept()));
    connect(buttons, SIGNAL(rejected()), this, SLOT(reject()));

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setSpacing(gap * 2);
    root->addWidget(guideBox);
    root->addWidget(exprBox);
    root->addWidget(m_errorLabel);
    root->addWidget(buttons);

    connect(m_kindCombo, SIGNAL(currentIndexChanged(int)), this, SLOT(onKindChanged()));
    connect(m_fcCombo, SIGNAL(currentIndexChanged(int)), this, SLOT(onFormEdited()));
    connect(m_dataTypeCombo, SIGNAL(currentIndexChanged(int)), this, SLOT(onFormEdited()));
    connect(m_byteOrderCombo, SIGNAL(currentIndexChanged(int)), this, SLOT(onFormEdited()));
    connect(m_addrEdit, SIGNAL(textEdited(QString)), this, SLOT(onFormEdited()));
    connect(m_countOrBitEdit, SIGNAL(textEdited(QString)), this, SLOT(onFormEdited()));
    connect(m_devIdxOrTimeEdit, SIGNAL(textEdited(QString)), this, SLOT(onFormEdited()));
    connect(m_bitSliceEdit, SIGNAL(textEdited(QString)), this, SLOT(onFormEdited()));
    connect(m_extra1Edit, SIGNAL(textEdited(QString)), this, SLOT(onFormEdited()));
    connect(m_extra2Edit, SIGNAL(textEdited(QString)), this, SLOT(onFormEdited()));
    connect(m_exprEdit, SIGNAL(textEdited(QString)), this, SLOT(onExpressionEdited()));

    if (initialRule.trimmed().isEmpty()) {
        populateChoicesForKind(QStringLiteral("YC"));
        m_addrEdit->setText(QStringLiteral("0000"));
        m_countOrBitEdit->setText(QStringLiteral("10"));
        m_devIdxOrTimeEdit->setText(QStringLiteral("1"));
        m_extra1Edit->setText(QStringLiteral("0"));
        m_extra2Edit->setText(QStringLiteral("0"));
        onFormEdited();
    } else {
        setRuleExpression(initialRule.trimmed());
    }
    fitDialogSize(this, 76, 28);
}

QString ModbusRuleEditDialog::ruleExpression() const {
    return m_exprEdit->text().trimmed();
}

void ModbusRuleEditDialog::setRuleExpression(const QString &expr) {
    m_syncing = true;
    m_exprEdit->setText(expr.trimmed());
    loadFormFromExpression(expr.trimmed());
    m_syncing = false;
    updatePreview();
}

void ModbusRuleEditDialog::populateChoicesForKind(const QString &kind) {
    QSignalBlocker b1(m_fcCombo);
    QSignalBlocker b2(m_dataTypeCombo);
    m_fcCombo->clear();
    m_dataTypeCombo->clear();

    const auto setRowVisible = [](QLabel *lbl, QWidget *w, bool vis) {
        lbl->setVisible(vis);
        w->setVisible(vis);
    };

    if (kind == QLatin1String("YC") || kind == QLatin1String("YM")) {
        m_fcCombo->addItem(StudioUi::tr("03 - 读保持寄存器"), QStringLiteral("03"));
        m_fcCombo->addItem(StudioUi::tr("04 - 读输入寄存器"), QStringLiteral("04"));
        m_countOrBitLabel->setText(StudioUi::tr("寄存器数量(Dec)"));
        m_devIdxOrTimeLabel->setText(StudioUi::tr("装置内起始序号(Dec)"));
        m_dataTypeLabel->setText(StudioUi::tr("数据类型"));
        m_dataTypeCombo->addItem(StudioUi::tr("0 - U16 无符号16位整数(1字)"), QStringLiteral("0"));
        m_dataTypeCombo->addItem(StudioUi::tr("1 - I16 有符号16位整数(1字)"), QStringLiteral("1"));
        m_dataTypeCombo->addItem(StudioUi::tr("2 - F32 IEEE754单精度浮点(2字)"), QStringLiteral("2"));
        m_dataTypeCombo->addItem(StudioUi::tr("3 - U32 无符号32位整数(2字)"), QStringLiteral("3"));
        m_dataTypeCombo->addItem(StudioUi::tr("4 - I32 有符号32位整数(2字)"), QStringLiteral("4"));
        m_dataTypeCombo->addItem(StudioUi::tr("5 - X16 混合符号16位整数(按符号掩码)"), QStringLiteral("5"));
        m_dataTypeCombo->addItem(StudioUi::tr("6 - Y32 混合符号32位整数(按符号掩码)"), QStringLiteral("6"));
        m_dataTypeCombo->addItem(StudioUi::tr("7 - F64 IEEE754双精度浮点(4字)"), QStringLiteral("7"));
        m_dataTypeCombo->addItem(StudioUi::tr("8 - BCD 4位十进制码(1字)"), QStringLiteral("8"));
        m_dataTypeCombo->addItem(StudioUi::tr("9 - U64 无符号64位整数(4字)"), QStringLiteral("9"));
        if (kind == QLatin1String("YC")) {
            m_dataTypeCombo->addItem(StudioUi::tr("A - 位段拆分(A|起始位:位宽|...)"), QStringLiteral("A"));
        }
        m_extra1Label->setText(StudioUi::tr("符号位掩码(Hex)"));
        m_extra1Edit->setPlaceholderText(StudioUi::tr("X16/Y32 用，如 0 或 00000002"));
        m_extra2Label->setText(StudioUi::tr("帧分解参数(Hex)"));
        m_extra2Edit->setPlaceholderText(StudioUi::tr("HHHHLLLL（高16位帧数，低16位每帧字数），0不分帧"));
        setRowVisible(m_fcCombo->parentWidget() ? m_countOrBitLabel : m_countOrBitLabel, m_countOrBitEdit, true);
        m_fcCombo->setEnabled(true);
        setRowVisible(m_dataTypeLabel, m_dataTypeCombo, true);
        setRowVisible(m_bitSliceLabel, m_bitSliceEdit, kind == QLatin1String("YC") &&
                                                           m_dataTypeCombo->currentData().toString() == QLatin1String("A"));
        setRowVisible(m_byteOrderLabel, m_byteOrderCombo, true);
        setRowVisible(m_extra1Label, m_extra1Edit, true);
        setRowVisible(m_extra2Label, m_extra2Edit, true);
    } else if (kind == QLatin1String("YX")) {
        m_fcCombo->addItem(StudioUi::tr("01 - 读线圈状态"), QStringLiteral("01"));
        m_fcCombo->addItem(StudioUi::tr("02 - 读离散输入状态"), QStringLiteral("02"));
        m_fcCombo->addItem(StudioUi::tr("03 - 读保持寄存器(按位/字解析遥信)"), QStringLiteral("03"));
        m_fcCombo->addItem(StudioUi::tr("04 - 读输入寄存器(按位/字解析遥信)"), QStringLiteral("04"));
        m_countOrBitLabel->setText(StudioUi::tr("读取数量(Dec)"));
        m_devIdxOrTimeLabel->setText(StudioUi::tr("装置内起始序号(Dec)"));
        m_dataTypeLabel->setText(StudioUi::tr("寄存器遥信解析方式"));
        m_dataTypeCombo->addItem(StudioUi::tr("0 - 按BIT位展开(16点/字)"), QStringLiteral("0"));
        m_dataTypeCombo->addItem(StudioUi::tr("1 - 按WORD整字解析(1点/字)"), QStringLiteral("1"));
        m_dataTypeCombo->addItem(StudioUi::tr("2 - 取高字节(1点/字)"), QStringLiteral("2"));
        m_dataTypeCombo->addItem(StudioUi::tr("3 - 取低字节(1点/字)"), QStringLiteral("3"));
        m_dataTypeCombo->addItem(StudioUi::tr("4 - 按寄存器位域展开(16点/字)"), QStringLiteral("4"));
        m_extra1Label->setText(StudioUi::tr("合位判定值(Hex)"));
        m_extra1Edit->setPlaceholderText(StudioUi::tr("WORD/高低字节模式合位匹配值，0表示原值输出"));
        m_extra2Label->setText(StudioUi::tr("帧分解参数(Hex)"));
        m_extra2Edit->setPlaceholderText(StudioUi::tr("HHHHLLLL，0表示不分帧"));
        m_fcCombo->setEnabled(true);
        setRowVisible(m_dataTypeLabel, m_dataTypeCombo, true);
        setRowVisible(m_bitSliceLabel, m_bitSliceEdit, false);
        setRowVisible(m_byteOrderLabel, m_byteOrderCombo, false);
        setRowVisible(m_extra1Label, m_extra1Edit, true);
        setRowVisible(m_extra2Label, m_extra2Edit, true);
    } else if (kind == QLatin1String("YK")) {
        m_fcCombo->addItem(StudioUi::tr("05 - 写单线圈"), QStringLiteral("05"));
        m_fcCombo->addItem(StudioUi::tr("06 - 写单保持寄存器"), QStringLiteral("06"));
        m_countOrBitLabel->setText(StudioUi::tr("数量(Dec)"));
        m_devIdxOrTimeLabel->setText(StudioUi::tr("装置内遥控序号(Dec)"));
        m_extra1Label->setText(StudioUi::tr("合分控制字(HHHHLLLL Hex)"));
        m_extra1Edit->setPlaceholderText(StudioUi::tr("高16位合闸值，低16位分闸值，如 FF000000"));
        m_extra2Label->setText(StudioUi::tr("合分地址偏移(HHHHLLLL Hex)"));
        m_extra2Edit->setPlaceholderText(StudioUi::tr("高16位合闸偏移，低16位分闸偏移，默认 00000000"));
        m_fcCombo->setEnabled(true);
        setRowVisible(m_dataTypeLabel, m_dataTypeCombo, false);
        setRowVisible(m_bitSliceLabel, m_bitSliceEdit, false);
        setRowVisible(m_byteOrderLabel, m_byteOrderCombo, false);
        setRowVisible(m_extra1Label, m_extra1Edit, true);
        setRowVisible(m_extra2Label, m_extra2Edit, true);
    } else if (kind == QLatin1String("YKB")) {
        m_fcCombo->addItem(StudioUi::tr("06 - 读改写单保持寄存器"), QStringLiteral("06"));
        m_fcCombo->addItem(StudioUi::tr("10 - 读改写多保持寄存器(FC16)"), QStringLiteral("10"));
        m_countOrBitLabel->setText(StudioUi::tr("位/位域定义(bit 或 起始位|位宽)"));
        m_countOrBitEdit->setPlaceholderText(StudioUi::tr("如 0 或 4|3（位宽 1..16）"));
        m_devIdxOrTimeLabel->setText(StudioUi::tr("装置内遥控序号(Dec)"));
        m_extra1Label->setText(StudioUi::tr("合分位域值(HHHHLLLL Hex)"));
        m_extra1Edit->setPlaceholderText(StudioUi::tr("如 00010000；填 00000000 表示按设定值直写位域"));
        m_extra2Label->setText(StudioUi::tr("合分地址偏移(HHHHLLLL Hex)"));
        m_extra2Edit->setPlaceholderText(StudioUi::tr("默认 00000000"));
        m_fcCombo->setEnabled(true);
        setRowVisible(m_dataTypeLabel, m_dataTypeCombo, false);
        setRowVisible(m_bitSliceLabel, m_bitSliceEdit, false);
        setRowVisible(m_byteOrderLabel, m_byteOrderCombo, false);
        setRowVisible(m_extra1Label, m_extra1Edit, true);
        setRowVisible(m_extra2Label, m_extra2Edit, true);
    } else if (kind == QLatin1String("YT")) {
        m_fcCombo->addItem(StudioUi::tr("06 - 写单保持寄存器(仅16位整型)"), QStringLiteral("06"));
        m_fcCombo->addItem(StudioUi::tr("10 - 写多保持寄存器(FC16)"), QStringLiteral("10"));
        m_countOrBitLabel->setText(StudioUi::tr("寄存器数量(Dec)"));
        m_devIdxOrTimeLabel->setText(StudioUi::tr("装置内遥调序号(Dec)"));
        m_dataTypeLabel->setText(StudioUi::tr("遥调编码类型"));
        m_dataTypeCombo->addItem(StudioUi::tr("0 - 16位有符号整数(1字)"), QStringLiteral("0"));
        m_dataTypeCombo->addItem(StudioUi::tr("1 - 32位单精度浮点(2字，需FC16)"), QStringLiteral("1"));
        m_dataTypeCombo->addItem(StudioUi::tr("2 - 32位有符号整数(2字，需FC16)"), QStringLiteral("2"));
        m_dataTypeCombo->addItem(StudioUi::tr("3 - 64位双精度浮点(4字，需FC16)"), QStringLiteral("3"));
        m_dataTypeCombo->addItem(StudioUi::tr("4 - 64位有符号整数(4字，需FC16)"), QStringLiteral("4"));
        m_fcCombo->setEnabled(true);
        setRowVisible(m_dataTypeLabel, m_dataTypeCombo, true);
        setRowVisible(m_bitSliceLabel, m_bitSliceEdit, false);
        setRowVisible(m_byteOrderLabel, m_byteOrderCombo, true);
        setRowVisible(m_extra1Label, m_extra1Edit, false);
        setRowVisible(m_extra2Label, m_extra2Edit, false);
    } else if (kind == QLatin1String("YTB")) {
        m_fcCombo->addItem(StudioUi::tr("06 - 读改写单保持寄存器"), QStringLiteral("06"));
        m_fcCombo->addItem(StudioUi::tr("10 - 读改写多保持寄存器(FC16)"), QStringLiteral("10"));
        m_countOrBitLabel->setText(StudioUi::tr("无符号位域定义(A|起始位:位宽)"));
        m_countOrBitEdit->setPlaceholderText(StudioUi::tr("如 A|8:4（位宽 1..16）"));
        m_devIdxOrTimeLabel->setText(StudioUi::tr("装置内遥调序号(Dec)"));
        m_extra1Label->setText(StudioUi::tr("最大允许设定值(Hex)"));
        m_extra1Edit->setPlaceholderText(StudioUi::tr("十六进制上限，如 F 或 A"));
        m_fcCombo->setEnabled(true);
        setRowVisible(m_dataTypeLabel, m_dataTypeCombo, false);
        setRowVisible(m_bitSliceLabel, m_bitSliceEdit, false);
        setRowVisible(m_byteOrderLabel, m_byteOrderCombo, false);
        setRowVisible(m_extra1Label, m_extra1Edit, true);
        setRowVisible(m_extra2Label, m_extra2Edit, false);
    } else {
        // 校时
        m_fcCombo->addItem(StudioUi::tr("10 - 写多保持寄存器(FC16)"), QStringLiteral("10"));
        m_fcCombo->setEnabled(false);
        m_countOrBitLabel->setText(StudioUi::tr("寄存器数量(Hex)"));
        m_countOrBitEdit->setPlaceholderText(StudioUi::tr("十六进制字数，如 6"));
        m_devIdxOrTimeLabel->setText(StudioUi::tr("时间字节位置串"));
        m_devIdxOrTimeEdit->setPlaceholderText(StudioUi::tr("如 YMDhms 或 BCD:yyMMddHHmmss"));
        setRowVisible(m_dataTypeLabel, m_dataTypeCombo, false);
        setRowVisible(m_bitSliceLabel, m_bitSliceEdit, false);
        setRowVisible(m_byteOrderLabel, m_byteOrderCombo, false);
        setRowVisible(m_extra1Label, m_extra1Edit, false);
        setRowVisible(m_extra2Label, m_extra2Edit, false);
    }
}

void ModbusRuleEditDialog::onKindChanged() {
    if (m_syncing) {
        return;
    }
    const QString kind = m_kindCombo->currentData().toString();
    populateChoicesForKind(kind);
    if (kind == QLatin1String("YC") || kind == QLatin1String("YM")) {
        m_countOrBitEdit->setText(QStringLiteral("10"));
        m_devIdxOrTimeEdit->setText(QStringLiteral("1"));
        m_extra1Edit->setText(QStringLiteral("0"));
        m_extra2Edit->setText(QStringLiteral("0"));
    } else if (kind == QLatin1String("YX")) {
        m_countOrBitEdit->setText(QStringLiteral("16"));
        m_devIdxOrTimeEdit->setText(QStringLiteral("1"));
        m_extra1Edit->setText(QStringLiteral("0"));
        m_extra2Edit->setText(QStringLiteral("0"));
    } else if (kind == QLatin1String("YK")) {
        m_countOrBitEdit->setText(QStringLiteral("1"));
        m_devIdxOrTimeEdit->setText(QStringLiteral("1"));
        m_extra1Edit->setText(QStringLiteral("FF000000"));
        m_extra2Edit->setText(QStringLiteral("00000000"));
    } else if (kind == QLatin1String("YKB")) {
        m_countOrBitEdit->setText(QStringLiteral("0|1"));
        m_devIdxOrTimeEdit->setText(QStringLiteral("1"));
        m_extra1Edit->setText(QStringLiteral("00010000"));
        m_extra2Edit->setText(QStringLiteral("00000000"));
    } else if (kind == QLatin1String("YT")) {
        m_countOrBitEdit->setText(QStringLiteral("1"));
        m_devIdxOrTimeEdit->setText(QStringLiteral("1"));
    } else if (kind == QLatin1String("YTB")) {
        m_countOrBitEdit->setText(QStringLiteral("A|0:4"));
        m_devIdxOrTimeEdit->setText(QStringLiteral("1"));
        m_extra1Edit->setText(QStringLiteral("F"));
    } else {
        m_countOrBitEdit->setText(QStringLiteral("6"));
        m_devIdxOrTimeEdit->setText(QStringLiteral("YMDhms"));
    }
    onFormEdited();
}

QString ModbusRuleEditDialog::buildExpressionFromForm() const {
    const QString kind = m_kindCombo->currentData().toString();
    const QString fc = m_fcCombo->currentData().toString();
    const QString addr = m_addrEdit->text().trimmed().isEmpty()
                             ? QStringLiteral("0000")
                             : m_addrEdit->text().trimmed().toUpper();
    const QString countOrBit = m_countOrBitEdit->text().trimmed();
    const QString devOrTime = m_devIdxOrTimeEdit->text().trimmed();

    if (kind == QLatin1String("YC") || kind == QLatin1String("YM")) {
        QString dtype = m_dataTypeCombo->currentData().toString();
        if (kind == QLatin1String("YC") && dtype == QLatin1String("A")) {
            dtype = m_bitSliceEdit->text().trimmed().isEmpty()
                        ? QStringLiteral("A|0:8|8:8")
                        : m_bitSliceEdit->text().trimmed();
        }
        const QString bo = m_byteOrderCombo->currentData().toString();
        const QString signHex = m_extra1Edit->text().trimmed().isEmpty()
                                    ? QStringLiteral("0")
                                    : m_extra1Edit->text().trimmed().toUpper();
        const QString splitHex = m_extra2Edit->text().trimmed().isEmpty()
                                     ? QStringLiteral("0")
                                     : m_extra2Edit->text().trimmed().toUpper();
        return QStringLiteral("%1=%2,%3,%4,%5,%6,%7,%8,%9")
            .arg(kind, fc, addr,
                 countOrBit.isEmpty() ? QStringLiteral("1") : countOrBit,
                 devOrTime.isEmpty() ? QStringLiteral("1") : devOrTime,
                 dtype, bo, signHex, splitHex);
    }
    if (kind == QLatin1String("YX")) {
        const QString dtype = m_dataTypeCombo->currentData().toString();
        const QString onHex = m_extra1Edit->text().trimmed().isEmpty()
                                  ? QStringLiteral("0")
                                  : m_extra1Edit->text().trimmed().toUpper();
        const QString splitHex = m_extra2Edit->text().trimmed().isEmpty()
                                     ? QStringLiteral("0")
                                     : m_extra2Edit->text().trimmed().toUpper();
        return QStringLiteral("YX=%1,%2,%3,%4,%5,%6,%7")
            .arg(fc, addr,
                 countOrBit.isEmpty() ? QStringLiteral("1") : countOrBit,
                 devOrTime.isEmpty() ? QStringLiteral("1") : devOrTime,
                 dtype, onHex, splitHex);
    }
    if (kind == QLatin1String("YK")) {
        const QString ctrlHex = m_extra1Edit->text().trimmed().isEmpty()
                                    ? QStringLiteral("FF000000")
                                    : m_extra1Edit->text().trimmed().toUpper();
        const QString offHex = m_extra2Edit->text().trimmed().isEmpty()
                                   ? QStringLiteral("00000000")
                                   : m_extra2Edit->text().trimmed().toUpper();
        return QStringLiteral("YK=%1,%2,%3,%4,%5,%6")
            .arg(fc, addr,
                 countOrBit.isEmpty() ? QStringLiteral("1") : countOrBit,
                 devOrTime.isEmpty() ? QStringLiteral("1") : devOrTime,
                 ctrlHex, offHex);
    }
    if (kind == QLatin1String("YKB")) {
        const QString ctrlHex = m_extra1Edit->text().trimmed().isEmpty()
                                    ? QStringLiteral("00010000")
                                    : m_extra1Edit->text().trimmed().toUpper();
        const QString offHex = m_extra2Edit->text().trimmed().isEmpty()
                                   ? QStringLiteral("00000000")
                                   : m_extra2Edit->text().trimmed().toUpper();
        return QStringLiteral("YKB=%1,%2,%3,%4,%5,%6")
            .arg(fc, addr,
                 countOrBit.isEmpty() ? QStringLiteral("0|1") : countOrBit,
                 devOrTime.isEmpty() ? QStringLiteral("1") : devOrTime,
                 ctrlHex, offHex);
    }
    if (kind == QLatin1String("YT")) {
        const QString ytType = m_dataTypeCombo->currentData().toString();
        const QString bo = m_byteOrderCombo->currentData().toString();
        return QStringLiteral("YT=%1,%2,%3,%4,%5,%6")
            .arg(fc, addr,
                 countOrBit.isEmpty() ? QStringLiteral("1") : countOrBit,
                 devOrTime.isEmpty() ? QStringLiteral("1") : devOrTime,
                 ytType, bo);
    }
    if (kind == QLatin1String("YTB")) {
        const QString maxHex = m_extra1Edit->text().trimmed().isEmpty()
                                   ? QStringLiteral("F")
                                   : m_extra1Edit->text().trimmed().toUpper();
        return QStringLiteral("YTB=%1,%2,%3,%4,0,%5")
            .arg(fc, addr,
                 countOrBit.isEmpty() ? QStringLiteral("A|0:4") : countOrBit,
                 devOrTime.isEmpty() ? QStringLiteral("1") : devOrTime,
                 maxHex);
    }
    return QStringLiteral("校时=%1,%2,%3")
        .arg(addr,
             countOrBit.isEmpty() ? QStringLiteral("6") : countOrBit.toUpper(),
             devOrTime.isEmpty() ? QStringLiteral("YMDhms") : devOrTime);
}

void ModbusRuleEditDialog::loadFormFromExpression(const QString &expr) {
    const QString cat = ruleCategoryOf(expr);
    const int eq = expr.indexOf(QLatin1Char('='));
    if (cat.isEmpty() || eq <= 0) {
        return;
    }
    const int kindIdx = m_kindCombo->findData(cat);
    if (kindIdx >= 0) {
        QSignalBlocker b(m_kindCombo);
        m_kindCombo->setCurrentIndex(kindIdx);
    }
    populateChoicesForKind(cat);

    QStringList vals = expr.mid(eq + 1).split(QLatin1Char(','));
    for (int i = 0; i < vals.size(); ++i) {
        vals[i] = vals.at(i).trimmed();
    }

    const auto selectData = [](QComboBox *box, const QString &val) {
        const int idx = box->findData(val.toUpper().rightJustified(box->itemData(0).toString().size(), QLatin1Char('0')));
        if (idx >= 0) {
            box->setCurrentIndex(idx);
            return;
        }
        const int exact = box->findData(val);
        if (exact >= 0) {
            box->setCurrentIndex(exact);
        }
    };

    if (cat == QLatin1String("校时")) {
        if (vals.size() > 0) {
            m_addrEdit->setText(vals.at(0));
        }
        if (vals.size() > 1) {
            m_countOrBitEdit->setText(vals.at(1));
        }
        if (vals.size() > 2) {
            m_devIdxOrTimeEdit->setText(vals.at(2));
        }
        return;
    }

    if (vals.size() > 0) {
        selectData(m_fcCombo, vals.at(0));
    }
    if (vals.size() > 1) {
        m_addrEdit->setText(vals.at(1));
    }
    if (vals.size() > 2) {
        m_countOrBitEdit->setText(vals.at(2));
    }
    if (vals.size() > 3) {
        m_devIdxOrTimeEdit->setText(vals.at(3));
    }

    if (cat == QLatin1String("YC") || cat == QLatin1String("YM")) {
        if (vals.size() > 4) {
            const QString dt = vals.at(4);
            if (!dt.isEmpty() && (dt.at(0) == QLatin1Char('A') || dt.at(0) == QLatin1Char('a'))) {
                selectData(m_dataTypeCombo, QStringLiteral("A"));
                m_bitSliceEdit->setText(dt);
                m_bitSliceLabel->setVisible(true);
                m_bitSliceEdit->setVisible(true);
            } else {
                selectData(m_dataTypeCombo, dt);
                m_bitSliceLabel->setVisible(false);
                m_bitSliceEdit->setVisible(false);
            }
        }
        if (vals.size() > 5) {
            bool ok = false;
            const int bo = vals.at(5).toInt(&ok, 16) & 0xFF;
            if (ok) {
                selectData(m_byteOrderCombo, QString::number(bo));
            }
        }
        m_extra1Edit->setText(vals.size() > 6 ? vals.at(6) : QStringLiteral("0"));
        m_extra2Edit->setText(vals.size() > 7 ? vals.at(7) : QStringLiteral("0"));
    } else if (cat == QLatin1String("YX")) {
        if (vals.size() > 4) {
            selectData(m_dataTypeCombo, vals.at(4));
        }
        m_extra1Edit->setText(vals.size() > 5 ? vals.at(5) : QStringLiteral("0"));
        m_extra2Edit->setText(vals.size() > 6 ? vals.at(6) : QStringLiteral("0"));
    } else if (cat == QLatin1String("YK") || cat == QLatin1String("YKB")) {
        m_extra1Edit->setText(vals.size() > 4 ? vals.at(4) : QStringLiteral("00010000"));
        m_extra2Edit->setText(vals.size() > 5 ? vals.at(5) : QStringLiteral("00000000"));
    } else if (cat == QLatin1String("YT")) {
        if (vals.size() > 4) {
            selectData(m_dataTypeCombo, vals.at(4));
        }
        if (vals.size() > 5) {
            bool ok = false;
            const int bo = vals.at(5).toInt(&ok, 16) & 0xFF;
            if (ok) {
                selectData(m_byteOrderCombo, QString::number(bo));
            }
        }
    } else if (cat == QLatin1String("YTB")) {
        m_extra1Edit->setText(vals.size() > 5 ? vals.at(5) : QStringLiteral("F"));
    }
}

void ModbusRuleEditDialog::onFormEdited() {
    if (m_syncing) {
        return;
    }
    const QString kind = m_kindCombo->currentData().toString();
    if (kind == QLatin1String("YC")) {
        const bool isSlice = m_dataTypeCombo->currentData().toString() == QLatin1String("A");
        m_bitSliceLabel->setVisible(isSlice);
        m_bitSliceEdit->setVisible(isSlice);
    }
    if (kind == QLatin1String("YT")) {
        // 多寄存器遥调自动切换到 FC16 (0x10)
        const int ytType = m_dataTypeCombo->currentData().toString().toInt();
        if (ytType >= 1 && m_fcCombo->currentData().toString() == QLatin1String("06")) {
            QSignalBlocker b(m_fcCombo);
            const int idx10 = m_fcCombo->findData(QStringLiteral("10"));
            if (idx10 >= 0) {
                m_fcCombo->setCurrentIndex(idx10);
            }
            const int needRegs = (ytType >= 3) ? 4 : 2;
            m_countOrBitEdit->setText(QString::number(needRegs));
        }
    }
    m_syncing = true;
    m_exprEdit->setText(buildExpressionFromForm());
    m_syncing = false;
    updatePreview();
}

void ModbusRuleEditDialog::onExpressionEdited() {
    if (m_syncing) {
        return;
    }
    m_syncing = true;
    loadFormFromExpression(m_exprEdit->text().trimmed());
    m_syncing = false;
    updatePreview();
}

void ModbusRuleEditDialog::updatePreview() {
    m_errorLabel->hide();
    const QString expr = ruleExpression();
    protocol::ModbusUnitModel model;
    QString err;
    if (expr.isEmpty()) {
        m_summaryLabel->setText(QString());
        return;
    }
    if (!protocol::parseModbusModelRule(expr, &model, &err)) {
        m_summaryLabel->setText(StudioUi::tr("语法待修正：%1").arg(err));
    } else {
        m_summaryLabel->setText(StudioUi::tr("语义预览：%1")
                                    .arg(protocol::describeModbusModelRule(expr)));
    }
}

void ModbusRuleEditDialog::accept() {
    const QString expr = ruleExpression();
    protocol::ModbusUnitModel model;
    QString err;
    if (!protocol::parseModbusModelRule(expr, &model, &err) || model.rawRules.isEmpty()) {
        m_errorLabel->setText(err.isEmpty() ? StudioUi::tr("规则表达式不能为空") : err);
        m_errorLabel->show();
        m_exprEdit->setFocus();
        return;
    }
    m_exprEdit->setText(model.rawRules.first());
    QDialog::accept();
}

/* ---------------- ModbusBatchTextDialog ---------------- */

ModbusBatchTextDialog::ModbusBatchTextDialog(const QStringList &initialRules, QWidget *parent)
    : QDialog(parent),
      m_editor(new QPlainTextEdit(this)),
      m_errorLabel(new arp::ui::StatusLabel(QString(), this)),
      m_parsedRules() {
    setObjectName(QStringLiteral("dialog.modbusBatchText"));
    setWindowTitle(StudioUi::tr("批量编辑 / XML <param> 粘贴 Modbus 保留参数"));

    m_editor->setObjectName(QStringLiteral("modbusBatchText.editor"));
    m_editor->setPlainText(initialRules.join(QLatin1Char('\n')));

    QLabel *hint = new arp::ui::WrapLabel(
        StudioUi::tr("每行一条规则（也支持以分号 ; 分隔，或直接粘贴现场 XML 配置中的 "
                     "<param>YC=03,0000,80,1,2,3,0,0</param> 段落，确定时自动校验全部规则）："),
        this);

    m_errorLabel->setObjectName(QStringLiteral("modbusBatchText.error"));
    m_errorLabel->setTone(arp::ui::StatusTone::Alarm);
    m_errorLabel->setWordWrap(true);
    m_errorLabel->hide();

    QDialogButtonBox *buttons = new QDialogButtonBox(this);
    buttons->addButton(StudioUi::tr("确定"), QDialogButtonBox::AcceptRole);
    buttons->addButton(StudioUi::tr("取消"), QDialogButtonBox::RejectRole);
    connect(buttons, SIGNAL(accepted()), this, SLOT(accept()));
    connect(buttons, SIGNAL(rejected()), this, SLOT(reject()));

    const int gap = arp::ui::Metrics::gap();
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setSpacing(gap * 2);
    root->addWidget(hint);
    root->addWidget(m_editor, 1);
    root->addWidget(m_errorLabel);
    root->addWidget(buttons);

    fitDialogSize(this, 82, 24);
}

QStringList ModbusBatchTextDialog::rules() const {
    return m_parsedRules;
}

void ModbusBatchTextDialog::accept() {
    protocol::ModbusUnitModel model;
    QString err;
    if (!protocol::parseModbusModelText(m_editor->toPlainText(), &model, true, nullptr, &err)) {
        m_errorLabel->setText(err);
        m_errorLabel->show();
        m_editor->setFocus();
        return;
    }
    m_parsedRules = model.rawRules;
    QDialog::accept();
}

/* ---------------- ModbusRulesWidget ---------------- */

ModbusRulesWidget::ModbusRulesWidget(const QString &gridObjectName, QWidget *parent)
    : QWidget(parent),
      m_buffer(nullptr),
      m_undoStack(nullptr),
      m_primaryColumn(),
      m_maxPrimaryBytes(800),
      m_overflowColumn(),
      m_maxOverflowBytes(480),
      m_editable(true),
      m_writingBuffer(false),
      m_rules(),
      m_model(new QStandardItemModel(this)),
      m_view(new arp::ui::DataTable(this)),
      m_addBtn(new QPushButton(StudioUi::tr("新增规则…"), this)),
      m_editBtn(new QPushButton(StudioUi::tr("编辑…"), this)),
      m_upBtn(new QPushButton(StudioUi::tr("上移"), this)),
      m_downBtn(new QPushButton(StudioUi::tr("下移"), this)),
      m_removeBtn(new QPushButton(StudioUi::tr("删除"), this)),
      m_batchBtn(new QPushButton(StudioUi::tr("批量文本 / XML粘贴…"), this)),
      m_statusLabel(new arp::ui::StatusLabel(QString(), this)) {
    m_view->setObjectName(gridObjectName);
    m_view->setModel(m_model);
    m_view->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_view->setSelectionMode(QAbstractItemView::SingleSelection);
    m_view->setEditTriggers(QAbstractItemView::NoEditTriggers);

    m_addBtn->setObjectName(QStringLiteral("modbusRules.add"));
    m_editBtn->setObjectName(QStringLiteral("modbusRules.edit"));
    m_upBtn->setObjectName(QStringLiteral("modbusRules.up"));
    m_downBtn->setObjectName(QStringLiteral("modbusRules.down"));
    m_removeBtn->setObjectName(QStringLiteral("modbusRules.remove"));
    m_batchBtn->setObjectName(QStringLiteral("modbusRules.batch"));
    m_statusLabel->setObjectName(QStringLiteral("modbusRules.status"));
    m_statusLabel->setWordWrap(true);

    const int gap = arp::ui::Metrics::gap();
    QHBoxLayout *btnRow = new QHBoxLayout;
    btnRow->setContentsMargins(0, 0, 0, 0);
    btnRow->setSpacing(gap);
    btnRow->addWidget(m_addBtn);
    btnRow->addWidget(m_editBtn);
    btnRow->addWidget(m_upBtn);
    btnRow->addWidget(m_downBtn);
    btnRow->addWidget(m_removeBtn);
    btnRow->addSpacing(gap);
    btnRow->addWidget(m_batchBtn);
    btnRow->addStretch(1);

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(gap);
    root->addLayout(btnRow);
    root->addWidget(m_view, 1);
    root->addWidget(m_statusLabel);

    connect(m_addBtn, SIGNAL(clicked()), this, SLOT(onAddRule()));
    connect(m_editBtn, SIGNAL(clicked()), this, SLOT(onEditRule()));
    connect(m_upBtn, SIGNAL(clicked()), this, SLOT(onMoveUp()));
    connect(m_downBtn, SIGNAL(clicked()), this, SLOT(onMoveDown()));
    connect(m_removeBtn, SIGNAL(clicked()), this, SLOT(onRemoveRule()));
    connect(m_batchBtn, SIGNAL(clicked()), this, SLOT(onBatchEdit()));
    connect(m_view->selectionModel(), SIGNAL(selectionChanged(QItemSelection, QItemSelection)),
            this, SLOT(updateActionStates()));
    connect(m_view, &QTableView::doubleClicked, this, [this](const QModelIndex &) {
        if (m_editable) {
            onEditRule();
        }
    });

    rebuildTable();
}

void ModbusRulesWidget::bindRecordBuffer(RecordBuffer *buffer, QUndoStack *undoStack,
                                         const QString &primaryColumn, int maxPrimaryBytes,
                                         const QString &overflowColumn, int maxOverflowBytes) {
    m_buffer = buffer;
    m_undoStack = undoStack;
    m_primaryColumn = primaryColumn;
    m_maxPrimaryBytes = maxPrimaryBytes;
    m_overflowColumn = overflowColumn;
    m_maxOverflowBytes = maxOverflowBytes;
    if (m_buffer != nullptr) {
        connect(m_buffer, SIGNAL(cellUpdated(int, int)), this, SLOT(reloadFromBuffer()));
        connect(m_buffer, SIGNAL(reloaded()), this, SLOT(reloadFromBuffer()));
        reloadFromBuffer();
    }
}

void ModbusRulesWidget::reloadFromBuffer() {
    if (m_writingBuffer || m_buffer == nullptr || m_buffer->count() == 0) {
        return;
    }
    const TableDef *def = m_buffer->definition();
    const int c1 = def != nullptr ? def->indexOf(m_primaryColumn) : -1;
    const int c2 = def != nullptr ? def->indexOf(m_overflowColumn) : -1;
    const QString v1 = c1 >= 0 ? m_buffer->value(0, c1) : QString();
    const QString v2 = c2 >= 0 ? m_buffer->value(0, c2) : QString();
    m_rules = protocol::extractCombinedModbusRuleLines(v1, v2);
    rebuildTable();
}

void ModbusRulesWidget::setRules(const QStringList &rules) {
    m_rules = rules;
    rebuildTable();
}

QStringList ModbusRulesWidget::rules() const {
    return m_rules;
}

void ModbusRulesWidget::setEditable(bool editable) {
    m_editable = editable;
    updateActionStates();
}

int ModbusRulesWidget::currentRow() const {
    const QModelIndex idx = m_view->currentIndex();
    return idx.isValid() ? idx.row() : -1;
}

bool ModbusRulesWidget::applyCandidateRules(const QStringList &nextRules) {
    protocol::ModbusUnitModel model;
    QString err;
    if (!protocol::parseModbusModelText(nextRules.join(QLatin1Char(';')), &model, true, nullptr,
                                        &err)) {
        arp::ui::Notice::warning(this, StudioUi::tr("Modbus 保留参数校验未通过"), err);
        return false;
    }

    QString exist1;
    QString exist2;
    int col1 = -1;
    int col2 = -1;
    if (m_buffer != nullptr && m_buffer->count() > 0 && m_buffer->definition() != nullptr) {
        col1 = m_buffer->definition()->indexOf(m_primaryColumn);
        col2 = m_buffer->definition()->indexOf(m_overflowColumn);
        if (col1 >= 0) {
            exist1 = m_buffer->value(0, col1);
        }
        if (col2 >= 0) {
            exist2 = m_buffer->value(0, col2);
        }
    }
    QString out1;
    QString out2;
    if (!protocol::splitModbusRulesForColumns(exist1, m_maxPrimaryBytes, exist2, m_maxOverflowBytes,
                                              model.rawRules, &out1, &out2, &err)) {
        arp::ui::Notice::warning(this, StudioUi::tr("容量超限"), err);
        return false;
    }

    m_rules = model.rawRules;
    if (m_buffer != nullptr && m_buffer->count() > 0) {
        m_writingBuffer = true;
        if (m_undoStack != nullptr) {
            QUndoCommand *macro = new QUndoCommand(StudioUi::tr("修改 Modbus 保留参数规则"));
            bool anyChange = false;
            if (col1 >= 0 && m_buffer->value(0, col1) != out1) {
                RecordBuffer::makeSetCell(m_buffer, 0, col1, out1, macro);
                anyChange = true;
            }
            if (col2 >= 0 && m_buffer->value(0, col2) != out2) {
                RecordBuffer::makeSetCell(m_buffer, 0, col2, out2, macro);
                anyChange = true;
            }
            if (anyChange) {
                m_undoStack->push(macro);
            } else {
                delete macro;
            }
        } else {
            if (col1 >= 0) {
                m_buffer->setValue(0, col1, out1);
            }
            if (col2 >= 0) {
                m_buffer->setValue(0, col2, out2);
            }
        }
        m_writingBuffer = false;
    }
    rebuildTable();
    emit rulesChanged();
    return true;
}

void ModbusRulesWidget::rebuildTable() {
    const int prevRow = currentRow();
    m_model->clear();
    m_model->setHorizontalHeaderLabels(QStringList()
                                       << StudioUi::tr("序号") << StudioUi::tr("类别")
                                       << StudioUi::tr("参数表达式")
                                       << StudioUi::tr("解析与控制语义"));
    for (int i = 0; i < m_rules.size(); ++i) {
        const QString &rule = m_rules.at(i);
        const QString cat = ruleCategoryOf(rule);
        QList<QStandardItem *> items;
        items << new QStandardItem(QString::number(i + 1))
              << new QStandardItem(categoryDisplayLabel(cat))
              << new QStandardItem(rule)
              << new QStandardItem(protocol::describeModbusModelRule(rule));
        for (int c = 0; c < items.size(); ++c) {
            items.at(c)->setEditable(false);
        }
        m_model->appendRow(items);
    }
    arp::ui::DataTable::fitColumns(m_view, 4, 60);
    if (prevRow >= 0 && prevRow < m_model->rowCount()) {
        m_view->selectRow(prevRow);
    } else if (m_model->rowCount() > 0) {
        m_view->selectRow(0);
    }

    protocol::ModbusUnitModel parsed;
    QString err;
    if (m_rules.isEmpty()) {
        m_statusLabel->setTone(arp::ui::StatusTone::Normal);
        m_statusLabel->setText(
            StudioUi::tr("当前未配置 Modbus 保留参数规则（按点表连续地址缺省轮询，或继承装置模板规则）。"));
    } else if (!protocol::parseModbusModelText(m_rules.join(QLatin1Char(';')), &parsed, true,
                                               nullptr, &err)) {
        m_statusLabel->setTone(arp::ui::StatusTone::Alarm);
        m_statusLabel->setText(StudioUi::tr("规则存在错误：%1").arg(err));
    } else {
        m_statusLabel->setTone(arp::ui::StatusTone::Normal);
        m_statusLabel->setText(
            StudioUi::tr("共 %1 条规则 → 拆分为遥测 %2 帧、遥信 %3 帧、遥脉 %4 帧，"
                         "遥控/位控 %5 条、遥调/位调 %6 条%7")
                .arg(m_rules.size())
                .arg(parsed.ycSegments.size())
                .arg(parsed.yxSegments.size())
                .arg(parsed.ymSegments.size())
                .arg(parsed.ykRules.size() + parsed.ykbRules.size())
                .arg(parsed.ytRules.size() + parsed.ytbRules.size())
                .arg(parsed.timeSync.enabled ? StudioUi::tr("、已启用对时") : QString()));
    }
    updateActionStates();
}

void ModbusRulesWidget::updateActionStates() {
    const int row = currentRow();
    const bool hasSel = row >= 0 && row < m_rules.size();
    m_addBtn->setEnabled(m_editable);
    m_editBtn->setEnabled(m_editable && hasSel);
    m_upBtn->setEnabled(m_editable && hasSel && row > 0);
    m_downBtn->setEnabled(m_editable && hasSel && row + 1 < m_rules.size());
    m_removeBtn->setEnabled(m_editable && hasSel);
    m_batchBtn->setEnabled(m_editable);
}

void ModbusRulesWidget::onAddRule() {
    ModbusRuleEditDialog dlg(QString(), this);
    if (dlg.exec() != QDialog::Accepted) {
        return;
    }
    QStringList next = m_rules;
    next.append(dlg.ruleExpression());
    if (applyCandidateRules(next)) {
        m_view->selectRow(m_rules.size() - 1);
    }
}

void ModbusRulesWidget::onEditRule() {
    const int row = currentRow();
    if (row < 0 || row >= m_rules.size()) {
        return;
    }
    ModbusRuleEditDialog dlg(m_rules.at(row), this);
    if (dlg.exec() != QDialog::Accepted) {
        return;
    }
    QStringList next = m_rules;
    next[row] = dlg.ruleExpression();
    if (applyCandidateRules(next)) {
        m_view->selectRow(row);
    }
}

void ModbusRulesWidget::onMoveUp() {
    const int row = currentRow();
    if (row <= 0 || row >= m_rules.size()) {
        return;
    }
    QStringList next = m_rules;
    qSwap(next[row], next[row - 1]);
    if (applyCandidateRules(next)) {
        m_view->selectRow(row - 1);
    }
}

void ModbusRulesWidget::onMoveDown() {
    const int row = currentRow();
    if (row < 0 || row + 1 >= m_rules.size()) {
        return;
    }
    QStringList next = m_rules;
    qSwap(next[row], next[row + 1]);
    if (applyCandidateRules(next)) {
        m_view->selectRow(row + 1);
    }
}

void ModbusRulesWidget::onRemoveRule() {
    const int row = currentRow();
    if (row < 0 || row >= m_rules.size()) {
        return;
    }
    QStringList next = m_rules;
    next.removeAt(row);
    applyCandidateRules(next);
}

void ModbusRulesWidget::onBatchEdit() {
    ModbusBatchTextDialog dlg(m_rules, this);
    if (dlg.exec() == QDialog::Accepted) {
        applyCandidateRules(dlg.rules());
    }
}

/* ---------------- editUnitModbusRulesDialog ---------------- */

bool editUnitModbusRulesDialog(StudioContext *context, const QString &unitId,
                               RecordBuffer *liveUnitBuffer, QUndoStack *undoStack,
                               bool editable, QWidget *parent) {
    if (context == nullptr || context->store() == nullptr || unitId.trimmed().isEmpty()) {
        return false;
    }
    StudioStore *store = context->store();
    const QString unitTable = QStringLiteral("RTUNITINFO");
    const TableDef *unitDef = findTable(unitTable);
    const int bufLine = liveUnitBuffer != nullptr ? liveUnitBuffer->findKey(unitId) : -1;
    const int storeRow = store->findRow(unitTable, QStringLiteral("UNITID"), unitId);
    if (unitDef == nullptr || (bufLine < 0 && storeRow < 0)) {
        return false;
    }

    const int nameCol = unitDef->indexOf(QStringLiteral("UNITNAME"));
    const int modelIdCol = unitDef->indexOf(QStringLiteral("UNITMODELID"));
    const int resInfoCol = unitDef->indexOf(QStringLiteral("RESINFO"));
    const int resCol = unitDef->indexOf(QStringLiteral("RES"));

    const auto readUnitCol = [&](int col, const char *colName) -> QString {
        if (bufLine >= 0 && col >= 0) {
            return liveUnitBuffer->value(bufLine, col);
        }
        return storeRow >= 0 ? store->cell(unitTable, storeRow, QLatin1String(colName)) : QString();
    };

    const QString unitName = readUnitCol(nameCol, "UNITNAME").trimmed();
    const QString modelId = readUnitCol(modelIdCol, "UNITMODELID").trimmed();
    const QString existingResInfo = readUnitCol(resInfoCol, "RESINFO");
    const QString existingRes = readUnitCol(resCol, "RES");
    const QStringList initialUnitRules =
        protocol::extractCombinedModbusRuleLines(existingResInfo, existingRes);

    const QString modelTable = QStringLiteral("CFGUNITMODEL");
    const TableDef *modelDef = findTable(modelTable);
    QString modelName;
    QString existingTplRes;
    QString existingTplResInfo;
    QStringList tplRules;
    const int modelRow =
        store->findRow(modelTable, QStringLiteral("UNITMODELID"), modelId);
    if (modelRow >= 0) {
        modelName = store->cell(modelTable, modelRow, QStringLiteral("UNITMODELNAME")).trimmed();
        existingTplRes = store->cell(modelTable, modelRow, QStringLiteral("RES"));
        existingTplResInfo = store->cell(modelTable, modelRow, QStringLiteral("RESINFO"));
        tplRules = protocol::extractCombinedModbusRuleLines(existingTplRes, existingTplResInfo);
    }

    QDialog dlg(parent);
    dlg.setObjectName(QStringLiteral("dialog.unitModbusRules"));
    dlg.setWindowTitle(StudioUi::tr("Modbus 规约解析与控制规则 - %1").arg(
        unitName.isEmpty() ? unitId : unitName));

    const int gap = arp::ui::Metrics::gap();
    QTabWidget *ruleTabs = new QTabWidget(&dlg);
    ruleTabs->setObjectName(QStringLiteral("tabs.unitModbusRules"));

    QWidget *unitTab = new QWidget(ruleTabs);
    QVBoxLayout *unitTabLayout = new QVBoxLayout(unitTab);
    unitTabLayout->setSpacing(gap);
    QGroupBox *unitBox = new QGroupBox(
        StudioUi::tr("本装置专属解析与控制规则（留空时自动继承所属模板默认规则）"), unitTab);
    QVBoxLayout *unitLayout = new QVBoxLayout(unitBox);
    unitLayout->setSpacing(gap);

    QHBoxLayout *helperRow = new QHBoxLayout;
    helperRow->setSpacing(gap);
    QPushButton *copyTplBtn =
        new QPushButton(StudioUi::tr("复制模板规则到本装置"), unitBox);
    copyTplBtn->setObjectName(QStringLiteral("unitModbusRules.copyFromModel"));
    QPushButton *clearBtn =
        new QPushButton(StudioUi::tr("清空本装置覆盖（恢复继承模板）"), unitBox);
    clearBtn->setObjectName(QStringLiteral("unitModbusRules.clearOverride"));
    helperRow->addWidget(copyTplBtn);
    helperRow->addWidget(clearBtn);
    helperRow->addStretch(1);
    unitLayout->addLayout(helperRow);

    ModbusRulesWidget *editor =
        new ModbusRulesWidget(QStringLiteral("grid.unit.modbusRules"), unitBox);
    editor->bindRecordBuffer(nullptr, nullptr, QStringLiteral("RESINFO"), 480,
                             QStringLiteral("RES"), 80);
    editor->setRules(initialUnitRules);
    editor->setEditable(editable);
    unitLayout->addWidget(editor, 1);
    unitTabLayout->addWidget(unitBox, 1);
    ruleTabs->addTab(unitTab, StudioUi::tr("本装置解析规则"));

    QWidget *tplTab = new QWidget(ruleTabs);
    QVBoxLayout *tplTabLayout = new QVBoxLayout(tplTab);
    tplTabLayout->setSpacing(gap);
    QGroupBox *tplBox = new QGroupBox(
        modelRow >= 0
            ? StudioUi::tr("所属装置模板默认规则（%1，同模板 Modbus 装置共享）")
                  .arg(modelName.isEmpty() ? modelId : modelName)
            : StudioUi::tr("当前装置未关联装置模板"),
        tplTab);
    QVBoxLayout *tplLayout = new QVBoxLayout(tplBox);
    tplLayout->setSpacing(gap);
    ModbusRulesWidget *tplEditor = nullptr;
    if (modelRow < 0) {
        QLabel *emptyTpl =
            new QLabel(StudioUi::tr("该装置未绑定装置模板，仅可配置本装置专属规则。"), tplBox);
        tplLayout->addWidget(emptyTpl);
    } else {
        tplEditor =
            new ModbusRulesWidget(QStringLiteral("grid.unitModbus.modelRules"), tplBox);
        tplEditor->setObjectName(QStringLiteral("widget.unitModbus.modelRules"));
        tplEditor->bindRecordBuffer(nullptr, nullptr, QStringLiteral("RES"), 800,
                                    QStringLiteral("RESINFO"), 480);
        tplEditor->setRules(tplRules);
        tplEditor->setEditable(editable);
        tplLayout->addWidget(tplEditor, 1);
    }
    tplTabLayout->addWidget(tplBox, 1);
    ruleTabs->addTab(tplTab,
                     modelRow >= 0
                         ? StudioUi::tr("所属模板默认规则（%1）")
                               .arg(modelName.isEmpty() ? modelId : modelName)
                         : StudioUi::tr("所属模板默认规则"));

    const auto syncCopyBtn = [copyTplBtn, editable, tplEditor]() {
        copyTplBtn->setEnabled(editable && tplEditor != nullptr && !tplEditor->rules().isEmpty());
    };
    clearBtn->setEnabled(editable);
    syncCopyBtn();
    QObject::connect(ruleTabs, &QTabWidget::currentChanged, &dlg,
                     [syncCopyBtn](int) { syncCopyBtn(); });
    QObject::connect(copyTplBtn, &QPushButton::clicked, &dlg, [editor, tplEditor]() {
        if (tplEditor != nullptr) {
            editor->setRules(tplEditor->rules());
        }
    });
    QObject::connect(clearBtn, &QPushButton::clicked, &dlg, [editor]() {
        editor->setRules(QStringList());
    });

    arp::ui::StatusLabel *errLabel = new arp::ui::StatusLabel(QString(), &dlg);
    errLabel->setObjectName(QStringLiteral("unitModbusRules.error"));
    errLabel->setTone(arp::ui::StatusTone::Alarm);
    errLabel->setWordWrap(true);
    errLabel->hide();

    QDialogButtonBox *buttons = new QDialogButtonBox(&dlg);
    if (editable) {
        buttons->addButton(StudioUi::tr("确定"), QDialogButtonBox::AcceptRole);
        buttons->addButton(StudioUi::tr("取消"), QDialogButtonBox::RejectRole);
    } else {
        buttons->addButton(StudioUi::tr("关闭"), QDialogButtonBox::RejectRole);
    }
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, [&]() {
        QString outResInfo;
        QString outRes;
        QString splitErr;
        if (!protocol::splitModbusRulesForColumns(existingResInfo, 480, existingRes, 80,
                                                  editor->rules(), &outResInfo, &outRes,
                                                  &splitErr)) {
            errLabel->setText(splitErr);
            errLabel->show();
            return;
        }
        QString outTplRes = existingTplRes;
        QString outTplResInfo = existingTplResInfo;
        if (tplEditor != nullptr) {
            if (!protocol::splitModbusRulesForColumns(existingTplRes, 800, existingTplResInfo, 480,
                                                      tplEditor->rules(), &outTplRes,
                                                      &outTplResInfo, &splitErr)) {
                errLabel->setText(splitErr);
                errLabel->show();
                return;
            }
        }
        const bool unitChanged = (outResInfo != existingResInfo || outRes != existingRes);
        const bool tplChanged =
            tplEditor != nullptr &&
            (outTplRes != existingTplRes || outTplResInfo != existingTplResInfo);
        if (!unitChanged && !tplChanged) {
            dlg.accept();
            return;
        }
        if (undoStack != nullptr) {
            QUndoCommand *macro =
                new QUndoCommand(StudioUi::tr("修改 Modbus 规约解析规则"));
            if (tplChanged && modelRow >= 0) {
                new StoreTwoCellsCommand(
                    store, modelTable, modelRow, QStringLiteral("RES"), existingTplRes, outTplRes,
                    QStringLiteral("RESINFO"), existingTplResInfo, outTplResInfo,
                    StudioUi::tr("修改模板 %1 解析规则")
                        .arg(modelName.isEmpty() ? modelId : modelName),
                    macro);
            }
            if (unitChanged) {
                if (bufLine >= 0) {
                    if (resInfoCol >= 0 && existingResInfo != outResInfo) {
                        RecordBuffer::makeSetCell(liveUnitBuffer, bufLine, resInfoCol, outResInfo,
                                                  macro);
                    }
                    if (resCol >= 0 && existingRes != outRes) {
                        RecordBuffer::makeSetCell(liveUnitBuffer, bufLine, resCol, outRes, macro);
                    }
                } else if (storeRow >= 0) {
                    new StoreTwoCellsCommand(
                        store, unitTable, storeRow, QStringLiteral("RESINFO"), existingResInfo,
                        outResInfo, QStringLiteral("RES"), existingRes, outRes,
                        StudioUi::tr("修改装置 %1 解析规则")
                            .arg(unitName.isEmpty() ? unitId : unitName),
                        macro);
                }
            }
            undoStack->push(macro);
        } else {
            if (tplChanged && modelRow >= 0 && modelDef != nullptr) {
                RecordRow tplRow = store->row(modelTable, modelRow);
                const int tr1 = modelDef->indexOf(QStringLiteral("RES"));
                const int tr2 = modelDef->indexOf(QStringLiteral("RESINFO"));
                if (tr1 >= 0) {
                    tplRow[tr1] = outTplRes;
                }
                if (tr2 >= 0) {
                    tplRow[tr2] = outTplResInfo;
                }
                QString dbErr;
                if (!store->updateRow(modelTable, modelRow, tplRow, &dbErr)) {
                    errLabel->setText(dbErr);
                    errLabel->show();
                    return;
                }
            }
            if (unitChanged) {
                if (bufLine >= 0) {
                    if (resInfoCol >= 0) {
                        liveUnitBuffer->setValue(bufLine, resInfoCol, outResInfo);
                    }
                    if (resCol >= 0) {
                        liveUnitBuffer->setValue(bufLine, resCol, outRes);
                    }
                } else if (storeRow >= 0) {
                    RecordRow updated = store->row(unitTable, storeRow);
                    if (resInfoCol >= 0) {
                        updated[resInfoCol] = outResInfo;
                    }
                    if (resCol >= 0) {
                        updated[resCol] = outRes;
                    }
                    QString dbErr;
                    if (!store->updateRow(unitTable, storeRow, updated, &dbErr)) {
                        errLabel->setText(dbErr);
                        errLabel->show();
                        return;
                    }
                }
            }
        }
        dlg.accept();
    });

    QVBoxLayout *root = new QVBoxLayout(&dlg);
    root->setSpacing(gap * 2);
    root->addWidget(ruleTabs, 1);
    root->addWidget(errLabel);
    root->addWidget(buttons);

    fitDialogSize(&dlg, 92, 30);
    return dlg.exec() == QDialog::Accepted;
}

}  // namespace studio
}  // namespace arp
