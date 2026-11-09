#include "arp_canvas/decision_signal_panel.h"

#include "arp_canvas/decision_policy_codec.h"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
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
      policyCombo_(new QComboBox(this)),
      symbolFileCombo_(new QComboBox(this)),
      recolorCheck_(new QCheckBox(tr("Recolor by state"), this)),
      blinkCheck_(new QCheckBox(tr("Blink on alarm"), this)),
      hideCheck_(new QCheckBox(tr("Hide when inactive"), this)),
      lampCheck_(new QCheckBox(tr("Lamp on / off"), this)),
      morphCheck_(new QCheckBox(tr("Morph via SYMBOLFILEINFO.FILEID"), this)),
      previewStateSpin_(new QSpinBox(this)),
      previewHint_(new QLabel(this)),
      applyButton_(new QPushButton(tr("Apply decision mapping"), this)),
      previewButton_(new QPushButton(tr("Preview state"), this)),
      saveButton_(new QPushButton(tr("Save via version channel"), this))
{
    previewHint_->setWordWrap(true);
    previewStateSpin_->setRange(0, 1);
    previewStateSpin_->setValue(1);

    signalKindCombo_->addItem(tr("RTDIGITAL"), static_cast<int>(PointTableKind::RtDigital));
    signalKindCombo_->addItem(tr("RTANALOG"), static_cast<int>(PointTableKind::RtAnalog));

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->addWidget(new QLabel(tr("Decision signal"), this));
    layout->addWidget(new QLabel(tr("Signal table"), this));
    layout->addWidget(signalKindCombo_);
    layout->addWidget(signalCombo_);
    layout->addWidget(new QLabel(tr("SYMBOLGRPINFO"), this));
    layout->addWidget(grpCombo_);
    layout->addWidget(new QLabel(tr("SYMBOLGRPPOLICYINFO"), this));
    layout->addWidget(policyCombo_);
    layout->addWidget(new QLabel(tr("SYMBOLFILEINFO.FILEID"), this));
    layout->addWidget(symbolFileCombo_);
    layout->addWidget(recolorCheck_);
    layout->addWidget(blinkCheck_);
    layout->addWidget(hideCheck_);
    layout->addWidget(lampCheck_);
    layout->addWidget(morphCheck_);
    layout->addWidget(new QLabel(tr("Preview state (0/1)"), this));
    layout->addWidget(previewStateSpin_);
    layout->addWidget(previewHint_);
    QHBoxLayout *buttons = new QHBoxLayout();
    buttons->addWidget(applyButton_);
    buttons->addWidget(previewButton_);
    layout->addLayout(buttons);
    layout->addWidget(saveButton_);
    setLayout(layout);

    connect(applyButton_, SIGNAL(clicked()), this, SLOT(onApply()));
    connect(previewButton_, SIGNAL(clicked()), this, SLOT(onPreview()));
    connect(saveButton_, SIGNAL(clicked()), this, SLOT(onSavePolicyRef()));
    connect(signalKindCombo_, SIGNAL(currentIndexChanged(int)), this, SLOT(onSignalKindChanged()));
    connect(policyCombo_, SIGNAL(currentIndexChanged(int)), this, SLOT(onPolicyChanged()));
}

void DecisionSignalPanel::reloadSignalCombo()
{
    signalCombo_->clear();
    if (db_ == 0) {
        return;
    }
    const PointTableKind kind = static_cast<PointTableKind>(signalKindCombo_->currentData().toInt());
    if (kind == PointTableKind::RtAnalog) {
        for (int i = 0; i < db_->analogRows().size(); ++i) {
            const RtAnalogRow &row = db_->analogRows().at(i);
            signalCombo_->addItem(tr("YC %1 %2").arg(row.YCSIGNALID).arg(row.YCSIGNALNAME),
                                  QVariant::fromValue(row.YCSIGNALID));
        }
    } else {
        for (int i = 0; i < db_->digitalRows().size(); ++i) {
            const RtDigitalRow &row = db_->digitalRows().at(i);
            signalCombo_->addItem(tr("YX %1 %2").arg(row.YXSIGNALID).arg(row.YXSIGNALNAME),
                                  QVariant::fromValue(row.YXSIGNALID));
        }
    }
}

void DecisionSignalPanel::loadEffectsFromRemark(const QString &remark)
{
    DecisionStateEffect off;
    DecisionStateEffect on;
    DecisionPolicyCodec::decodeRemark(remark, 0, &off);
    DecisionPolicyCodec::decodeRemark(remark, 1, &on);
    hideCheck_->setChecked(!off.visible);
    recolorCheck_->setChecked(on.fillColor.isValid());
    blinkCheck_->setChecked(on.blink || off.blink);
    lampCheck_->setChecked(on.lampOn);
    morphCheck_->setChecked(on.morphFileId > 0 || off.morphFileId > 0);
    if (on.morphFileId > 0) {
        const int idx = symbolFileCombo_->findData(QVariant::fromValue(on.morphFileId));
        if (idx >= 0) {
            symbolFileCombo_->setCurrentIndex(idx);
        }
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
    policyCombo_->clear();
    symbolFileCombo_->clear();
    signalCombo_->clear();
    if (db_ == 0) {
        return;
    }
    const QList<SymbolGrpInfoRow> grps = db_->symbolGroups();
    for (int i = 0; i < grps.size(); ++i) {
        grpCombo_->addItem(tr("%1 — %2").arg(grps.at(i).GRPID).arg(grps.at(i).GRPNAME),
                           QVariant::fromValue(grps.at(i).GRPID));
    }
    const QList<SymbolGrpPolicyInfoRow> policies = db_->symbolPolicies();
    for (int i = 0; i < policies.size(); ++i) {
        policyCombo_->addItem(tr("ID %1 GRPID %2 POLID %3")
                                  .arg(policies.at(i).ID)
                                  .arg(policies.at(i).GRPID)
                                  .arg(policies.at(i).POLID),
                              QVariant::fromValue(policies.at(i).ID));
    }
    const QList<SymbolFileInfoRow> files = db_->symbolFiles();
    for (int i = 0; i < files.size(); ++i) {
        symbolFileCombo_->addItem(tr("FILEID %1 %2").arg(files.at(i).FILEID).arg(files.at(i).GRANAME),
                                QVariant::fromValue(files.at(i).FILEID));
    }
    reloadSignalCombo();
}

void DecisionSignalPanel::setSelectedElementId(const QString &elementId)
{
    selectedId_ = elementId;
    CanvasElement element;
    if (!selectedElement(&element)) {
        previewHint_->setText(tr("Select a symbol"));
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
    if (d.signalKind == PointTableKind::RtAnalog) {
        signalKindCombo_->setCurrentIndex(1);
    } else {
        signalKindCombo_->setCurrentIndex(0);
    }
    reloadSignalCombo();
    if (d.policyRowId > 0) {
        const int pidx = policyCombo_->findData(QVariant::fromValue(d.policyRowId));
        if (pidx >= 0) {
            policyCombo_->setCurrentIndex(pidx);
        }
    }
    if (d.signalId > 0) {
        const int sidx = signalCombo_->findData(QVariant::fromValue(d.signalId));
        if (sidx >= 0) {
            signalCombo_->setCurrentIndex(sidx);
        }
    }
    if (db_ != 0 && d.policyRowId > 0) {
        SymbolGrpPolicyInfoRow policy;
        if (db_->findSymbolPolicy(d.policyRowId, &policy)) {
            loadEffectsFromRemark(policy.REMARK);
        }
    }
}

void DecisionSignalPanel::onSignalKindChanged()
{
    reloadSignalCombo();
}

void DecisionSignalPanel::onPolicyChanged()
{
    if (db_ == 0) {
        return;
    }
    SymbolGrpPolicyInfoRow policy;
    if (db_->findSymbolPolicy(policyCombo_->currentData().toLongLong(), &policy)) {
        loadEffectsFromRemark(policy.REMARK);
    }
}

DecisionStateEffect DecisionSignalPanel::effectFromUi(int state) const
{
    DecisionStateEffect effect;
    effect.visible = !(hideCheck_->isChecked() && state == 0);
    if (recolorCheck_->isChecked()) {
        effect.fillColor = state == 1 ? QColor(0, 204, 0) : QColor(128, 128, 128);
    }
    effect.blink = blinkCheck_->isChecked() && state == 1;
    effect.lampOn = lampCheck_->isChecked() && state == 1;
    if (morphCheck_->isChecked()) {
        effect.morphFileId = symbolFileCombo_->currentData().toLongLong();
    }
    return effect;
}

QString DecisionSignalPanel::buildRemarkFromUi() const
{
    return DecisionPolicyCodec::encodeRemark(effectFromUi(0), effectFromUi(1));
}

void DecisionSignalPanel::onApply()
{
    CanvasElement scratch;
    if (!selectedElement(&scratch) || document_ == 0 || db_ == 0) {
        return;
    }
    const qint64 policyRowId = policyCombo_->currentData().toLongLong();
    const QString remark = buildRemarkFromUi();
    db_->updateSymbolPolicyRemark(policyRowId, remark);

    QList<CanvasElement> &elements = document_->sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        if (elements[i].id != selectedId_) {
            continue;
        }
        ElementDecisionConfig &d = elements[i].decision;
        d.signalKind = static_cast<PointTableKind>(signalKindCombo_->currentData().toInt());
        d.signalId = signalCombo_->currentData().toLongLong();
        d.GRPID = grpCombo_->currentData().toLongLong();
        d.policyRowId = policyRowId;
        d.symbolFileId = symbolFileCombo_->currentData().toLongLong();
        SymbolGrpPolicyInfoRow policy;
        if (db_->findSymbolPolicy(policyRowId, &policy)) {
            d.POLID = policy.POLID;
        }

        PointBinding binding;
        binding.elementId = selectedId_;
        binding.tableKind = d.signalKind;
        binding.signalId = d.signalId;
        db_->lookupBindingMeta(d.signalKind, d.signalId, &binding.equipId, &binding.pointId, &binding.unitId,
                               &binding.unitModelId);
        document_->sceneData().setBinding(binding);
        previewHint_->setText(tr("Rules in SYMBOLGRPPOLICYINFO.REMARK; refs in PICFILEINFO.QTCONTENT."));
        break;
    }
}

void DecisionSignalPanel::onPreview()
{
    onApply();
    if (scene_ != 0 && db_ != 0) {
        SymbolGrpPolicyInfoRow policy;
        if (db_->findSymbolPolicy(policyCombo_->currentData().toLongLong(), &policy)) {
            scene_->applyDecisionPreview(selectedId_, policy.REMARK, previewStateSpin_->value());
        }
    }
    previewHint_->setText(tr("Preview applied on canvas (studio only)."));
}

void DecisionSignalPanel::onSavePolicyRef()
{
    if (document_ == 0 || saveService_ == 0 || db_ == 0) {
        return;
    }
    onApply();
    QString error;
    const qint64 policyRowId = policyCombo_->currentData().toLongLong();
    if (!saveService_->saveSymbolPolicyRemark(policyRowId, buildRemarkFromUi(), &error)) {
        QMessageBox::warning(this, tr("Save failed"), error);
        return;
    }
    CanvasSaveOptions options;
    options.modifyUser = QString::fromLatin1("canvas");
    options.saveUser = QString::fromLatin1("canvas");
    options.indexType = 2;
    if (!saveService_->saveDocument(document_, options, &error)) {
        QMessageBox::warning(this, tr("Save failed"), error);
        return;
    }
    QMessageBox::information(
        this,
        tr("Saved"),
        tr("SYMBOLGRPPOLICYINFO.REMARK and PICFILEINFO.QTCONTENT updated via version channel."));
}

} // namespace canvas
} // namespace arp
