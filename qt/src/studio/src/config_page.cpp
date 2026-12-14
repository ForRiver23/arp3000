#include "arp/studio/config_page.h"

namespace arp {
namespace studio {

ConfigPage::ConfigPage(QWidget *parent) : QWidget(parent), m_editable(false) {}

ConfigPage::~ConfigPage() {}

bool ConfigPage::isModified() const {
    return false;
}

bool ConfigPage::save(QString *error) {
    Q_UNUSED(error);
    return true;
}

QUndoStack *ConfigPage::undoStack() {
    return nullptr;
}

QList<QToolBar *> ConfigPage::pageToolBars() {
    return QList<QToolBar *>();
}

QMenu *ConfigPage::pageMenu(PageMenu which) {
    Q_UNUSED(which);
    return nullptr;
}

bool ConfigPage::supportsEdit(EditAction action) const {
    Q_UNUSED(action);
    return false;
}

void ConfigPage::triggerEdit(EditAction action) {
    Q_UNUSED(action);
}

void ConfigPage::focusObject(const QString &objectKey) {
    Q_UNUSED(objectKey);
}

void ConfigPage::runCheck(StudioContext *context) {
    Q_UNUSED(context);
}

QList<const RecordBuffer *> ConfigPage::checkBuffers() const {
    return QList<const RecordBuffer *>();
}

void ConfigPage::setEditable(bool editable) {
    if (m_editable == editable) {
        return;
    }
    m_editable = editable;
    emit editStateChanged();
}

bool ConfigPage::isEditable() const {
    return m_editable;
}

QString ConfigPage::statusHint() const {
    return QString();
}

}  // namespace studio
}  // namespace arp
