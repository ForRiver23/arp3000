#include "archive_runner.h"

#include <QCoreApplication>
#include <QProgressDialog>

namespace arp {
namespace dbmaint {

namespace {

const int kSteps = 1000;

}  // namespace

ArchiveRunner::ArchiveRunner(QWidget *parent, const QString &title)
    : m_parent(parent)
    , m_hadParent(parent != nullptr)
    , m_dialog(new QProgressDialog(parent))
    , m_title(title)
    , m_cancelled(false) {
    m_dialog->setWindowTitle(title);
    m_dialog->setLabelText(title);
    m_dialog->setCancelButtonText(QCoreApplication::translate("arp::dbmaint::ArchiveRunner", "取消"));
    m_dialog->setRange(0, kSteps);
    m_dialog->setValue(0);
    m_dialog->setMinimumDuration(0);
    m_dialog->setAutoClose(false);
    m_dialog->setAutoReset(false);
    m_dialog->setWindowModality(Qt::ApplicationModal);
    m_dialog->show();
    QCoreApplication::processEvents();
    if (m_dialog.isNull() || (m_hadParent && m_parent.isNull()) || m_dialog->wasCanceled()) {
        m_cancelled = true;
    }
}

ArchiveRunner::~ArchiveRunner() {
    if (!m_dialog.isNull()) {
        m_dialog->close();
        delete m_dialog.data();
    }
}

void ArchiveRunner::report(qint64 done, qint64 total, const QString &text) {
    if (m_cancelled || m_dialog.isNull() || (m_hadParent && m_parent.isNull())) {
        m_cancelled = true;
        return;
    }
    const int value = total > 0 ? static_cast<int>(qMin<qint64>(kSteps, done * kSteps / total)) : 0;
    m_dialog->setValue(value);
    if (!text.isEmpty()) {
        m_dialog->setLabelText(QStringLiteral("%1：%2").arg(m_title, text));
    }
    QCoreApplication::processEvents();
    if (m_dialog.isNull() || (m_hadParent && m_parent.isNull()) || m_dialog->wasCanceled()) {
        m_cancelled = true;
    }
}

bool ArchiveRunner::cancelled() const {
    if (m_cancelled || m_dialog.isNull() || (m_hadParent && m_parent.isNull())) {
        m_cancelled = true;
        return true;
    }
    QCoreApplication::processEvents();
    if (m_dialog.isNull() || (m_hadParent && m_parent.isNull()) || m_dialog->wasCanceled()) {
        m_cancelled = true;
    }
    return m_cancelled;
}

void ArchiveRunner::requestCancel() {
    m_cancelled = true;
    if (!m_dialog.isNull()) {
        m_dialog->cancel();
    }
}

}  // namespace dbmaint
}  // namespace arp
