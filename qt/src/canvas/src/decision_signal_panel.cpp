#include "arp_canvas/decision_signal_panel.h"

#include "arp_canvas/decision_appearance.h"
#include "arp_canvas/symbol_canvas_display_link.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QStringList>
#include <QVBoxLayout>

namespace arp {
namespace canvas {

DecisionSignalPanel::DecisionSignalPanel(QWidget *parent)
    : QWidget(parent),
      document_(0),
      scene_(0),
      db_(0),
      saveService_(0),
      signalKindCombo_(new QComboBox(this)),
      signalCombo_(new QComboBox(this)),
      grpCombo_(new QComboBox(this)),
      policySummary_(new QLabel(this)),
      previewStateSpin_(new QSpinBox(this)),
      previewHint_(new QLabel(this)),
      applyButton_(new QPushButton(tr("应用决策映射"), this)),
      previewButton_(new QPushButton(tr("预览状态"), this)),
      saveButton_(new QPushButton(tr("经版本通道保存"), this))
{
    previewHint_->setWordWrap(true);
    policySummary_->setWordWrap(true);
    policySummary_->setMinimumHeight(fontMetrics().lineSpacing() * 2);
    previewHint_->setMinimumHeight(fontMetrics().lineSpacing() * 2);
    previewStateSpin_->setRange(0, 1);
    previewStateSpin_->setValue(1);

    signalKindCombo_->addItem(tr("遥信"), static_cast<int>(PointTableKind::RtDigital));
    signalKindCombo_->addItem(tr("遥测"), static_cast<int>(PointTableKind::RtAnalog));

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(2, 2, 2, 2);
    layout->setSizeConstraint(QLayout::SetMinimumSize);
    layout->setSpacing(4);
    layout->addWidget(new QLabel(tr("决策信号"), this));
    layout->addWidget(new QLabel(tr("信号表"), this));
    layout->addWidget(signalKindCombo_);
    layout->addWidget(signalCombo_);
    layout->addWidget(new QLabel(tr("符号组"), this));
    layout->addWidget(grpCombo_);
    layout->addWidget(new QLabel(tr("显示策略"), this));
    layout->addWidget(policySummary_);
    layout->addWidget(new QLabel(tr("模拟状态（0/1）"), this));
    layout->addWidget(previewStateSpin_);
    layout->addWidget(previewHint_);
    QHBoxLayout *buttons = new QHBoxLayout();
    buttons->setContentsMargins(0, 0, 0, 0);
    buttons->setSpacing(4);
    buttons->addWidget(applyButton_);
    buttons->addWidget(previewButton_);
    layout->addLayout(buttons);
    layout->addWidget(saveButton_);
    setLayout(layout);

    connect(applyButton_, SIGNAL(clicked()), this, SLOT(onApply()));
    connect(previewButton_, SIGNAL(clicked()), this, SLOT(onPreview()));
    connect(saveButton_, SIGNAL(clicked()), this, SLOT(onSavePolicyRef()));
    connect(signalKindCombo_, SIGNAL(currentIndexChanged(int)), this, SLOT(onSignalKindChanged()));
    connect(grpCombo_, SIGNAL(currentIndexChanged(int)), this, SLOT(onGroupChanged()));
}

void DecisionSignalPanel::reloadSignalCombo()
{
    signalCombo_->clear();
    if (db_ == 0) {
        return;
    }
    const PointTableKind kind = static_cast<PointTableKind>(signalKindCombo_->currentData().toInt());
    if (kind == PointTableKind::RtAnalog) {
        const QList<RtAnalogRow> rows = db_->analogRows();
        for (int i = 0; i < rows.size(); ++i) {
            signalCombo_->addItem(tr("遥测 %1 %2").arg(rows.at(i).YCSIGNALID).arg(rows.at(i).YCSIGNALNAME),
                                  QVariant::fromValue(rows.at(i).YCSIGNALID));
        }
    } else {
        const QList<RtDigitalRow> rows = db_->digitalRows();
        for (int i = 0; i < rows.size(); ++i) {
            signalCombo_->addItem(tr("遥信 %1 %2").arg(rows.at(i).YXSIGNALID).arg(rows.at(i).YXSIGNALNAME),
                                  QVariant::fromValue(rows.at(i).YXSIGNALID));
        }
    }
}

void DecisionSignalPanel::reloadPolicySummary()
{
    if (db_ == 0) {
        policySummary_->clear();
        return;
    }
    const qint64 grpId = grpCombo_->currentData().toLongLong();
    const QList<SymbolGrpPolicyInfoRow> policies = db_->symbolPolicies();
    QStringList lines;
    for (int i = 0; i < policies.size(); ++i) {
        const SymbolGrpPolicyInfoRow &row = policies.at(i);
        if (row.GRPID != grpId) {
            continue;
        }
        if (row.POLID == arp::symbols::SymbolCanvasDisplay::colorPolicyPolId()
            || row.POLID == arp::symbols::SymbolCanvasDisplay::flashPolicyPolId()
            || row.POLID == arp::symbols::SymbolCanvasDisplay::visibilityPolicyPolId()
            || row.POLID == arp::symbols::SymbolCanvasDisplay::multistatePolicyPolId()) {
            QString effectName;
            if (row.POLID == arp::symbols::SymbolCanvasDisplay::colorPolicyPolId()) {
                effectName = tr("变色");
            } else if (row.POLID == arp::symbols::SymbolCanvasDisplay::flashPolicyPolId()) {
                effectName = tr("闪烁");
            } else if (row.POLID == arp::symbols::SymbolCanvasDisplay::visibilityPolicyPolId()) {
                effectName = tr("显隐");
            } else if (row.POLID == arp::symbols::SymbolCanvasDisplay::multistatePolicyPolId()) {
                effectName = tr("多态");
            }
            lines.append(tr("%1 — %2").arg(effectName).arg(row.REMARK));
        }
    }
    if (lines.isEmpty()) {
        policySummary_->setText(tr("该组没有变色、闪烁、显隐、多态策略。"));
    } else {
        policySummary_->setText(lines.join(QString::fromLatin1("\n")));
    }
}

void DecisionSignalPanel::fileIdsForGroup(qint64 grpId, qint64 *fileOff, qint64 *fileOn) const
{
    qint64 off = 0;
    qint64 on = 0;
    if (db_ == 0) {
        return;
    }
    const QList<SymbolFileInfoRow> files = db_->symbolFiles();
    for (int i = 0; i < files.size(); ++i) {
        if (files.at(i).GRPID != grpId || files.at(i).FILEID <= 0) {
            continue;
        }
        if (off == 0 || files.at(i).FILEID < off) {
            off = files.at(i).FILEID;
        }
        if (files.at(i).FILEID > on) {
            on = files.at(i).FILEID;
        }
    }
    if (fileOff != 0) {
        *fileOff = off;
    }
    if (fileOn != 0) {
        *fileOn = on;
    }
}

void DecisionSignalPanel::setContext(CanvasDocument *document,
                                     WiringScene *scene,
                                     MockCanvasDbSession *db,
                                     CanvasSaveService *saveService)
{
    document_ = document;
    scene_ = scene;
    db_ = db;
    saveService_ = saveService;

    grpCombo_->clear();
    if (db_ == 0) {
        return;
    }
    const QList<SymbolGrpInfoRow> grps = db_->symbolGroups();
    for (int i = 0; i < grps.size(); ++i) {
        grpCombo_->addItem(tr("%1 — %2").arg(grps.at(i).GRPID).arg(grps.at(i).GRPNAME),
                           QVariant::fromValue(grps.at(i).GRPID));
    }
    reloadSignalCombo();
    reloadPolicySummary();
}

void DecisionSignalPanel::setSelectedElementId(const QString &elementId)
{
    selectedId_ = elementId;
    CanvasElement element;
    if (!selectedElement(&element)) {
        previewHint_->setText(tr("请选择图元"));
        return;
    }
    loadFromElement(element);
}

bool DecisionSignalPanel::selectedElement(CanvasElement *element) const
{
    if (document_ == 0 || selectedId_.isEmpty() || element == 0) {
        return false;
    }
    const QList<CanvasElement> &elements = document_->sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        if (elements.at(i).id == selectedId_ && elements.at(i).chart.kind == ChartElementKind::None) {
            *element = elements.at(i);
            return true;
        }
    }
    return false;
}

void DecisionSignalPanel::loadFromElement(const CanvasElement &element)
{
    const ElementDecisionConfig &d = element.decision;
    signalKindCombo_->setCurrentIndex(d.signalKind == PointTableKind::RtAnalog ? 1 : 0);
    reloadSignalCombo();
    if (d.GRPID > 0) {
        const int gidx = grpCombo_->findData(QVariant::fromValue(d.GRPID));
        if (gidx >= 0) {
            grpCombo_->setCurrentIndex(gidx);
        }
    }
    if (d.signalId > 0) {
        const int sidx = signalCombo_->findData(QVariant::fromValue(d.signalId));
        if (sidx >= 0) {
            signalCombo_->setCurrentIndex(sidx);
        }
    }
    reloadPolicySummary();
}

void DecisionSignalPanel::onSignalKindChanged()
{
    reloadSignalCombo();
}

void DecisionSignalPanel::onGroupChanged()
{
    reloadPolicySummary();
}

void DecisionSignalPanel::onApply()
{
    CanvasElement scratch;
    if (!selectedElement(&scratch) || document_ == 0 || db_ == 0) {
        reloadPolicySummary();
        return;
    }
    const qint64 grpId = grpCombo_->currentData().toLongLong();
    QList<CanvasElement> &elements = document_->sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        if (elements[i].id != selectedId_) {
            continue;
        }
        ElementDecisionConfig &d = elements[i].decision;
        d.signalKind = static_cast<PointTableKind>(signalKindCombo_->currentData().toInt());
        d.signalId = signalCombo_->currentData().toLongLong();
        d.GRPID = grpId;
        d.POLID = 0;
        d.policyRowId = 0;
        qint64 fileOff = 0;
        qint64 fileOn = 0;
        fileIdsForGroup(grpId, &fileOff, &fileOn);
        d.symbolFileId = fileOn;

        PointBinding binding;
        binding.elementId = selectedId_;
        binding.tableKind = d.signalKind;
        binding.signalId = d.signalId;
        db_->lookupBindingMeta(d.signalKind, d.signalId, &binding.equipId, &binding.pointId, &binding.unitId,
                               &binding.unitModelId);
        document_->sceneData().setBinding(binding);
        break;
    }
    reloadPolicySummary();
    previewHint_->setText(tr("信号引用已保存。外观使用变色、闪烁、显隐和多态。"));
}

void DecisionSignalPanel::onPreview()
{
    onApply();
    if (scene_ == 0 || db_ == 0) {
        return;
    }
    const qint64 grpId = grpCombo_->currentData().toLongLong();
    qint64 fileOff = 0;
    qint64 fileOn = 0;
    fileIdsForGroup(grpId, &fileOff, &fileOn);
    const DecisionPreviewStyle style = decisionPreviewStyle(db_->symbolPolicies(),
                                                            grpId,
                                                            previewStateSpin_->value(),
                                                            fileOff,
                                                            fileOn);
    scene_->applyDecisionPreview(selectedId_, style);
    if (!style.usedColor || !style.usedFlash || !style.usedVisibility || !style.usedMultistate) {
        previewHint_->setText(tr("预览缺少变色、闪烁、显隐或多态之一。"));
        return;
    }
    previewHint_->setText(tr("预览使用变色、闪烁、显隐和多态。"));
}

void DecisionSignalPanel::onSavePolicyRef()
{
    if (document_ == 0 || saveService_ == 0) {
        return;
    }
    onApply();
    QString error;
    CanvasSaveOptions options;
    options.modifyUser = QString::fromLatin1("canvas");
    options.saveUser = QString::fromLatin1("canvas");
    options.indexType = 2;
    if (!saveService_->saveDocument(document_, options, &error)) {
        QMessageBox::warning(this, tr("保存失败"), error);
        return;
    }
    QMessageBox::information(this, tr("已保存"), tr("画面内容已通过版本通道更新。"));
}

} // namespace canvas
} // namespace arp
