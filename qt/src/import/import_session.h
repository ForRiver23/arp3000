#ifndef ARP_IMPORT_SESSION_H
#define ARP_IMPORT_SESSION_H

#include "import_db_backend.h"
#include "import_document.h"
#include "import_version_sync.h"

#include <QObject>
#include <QString>

namespace arp {
namespace import {

class ImportSession : public QObject {
    Q_OBJECT

public:
    explicit ImportSession(QObject *parent = 0);

    ImportDbBackend *backend();
    ImportVersionSync *versionSync();

    bool applyDocument(const ImportDocument &document, QString *errorMessage);
    void cancel();
    bool isCancelled() const;

signals:
    void progressChanged(int current, int total, const QString &message);

private:
    ImportDbBackend backend_;
    ImportVersionSync versionSync_;
    bool cancelled_;

    bool writeRow(const ImportRow &row, QString *errorMessage);
};

} // namespace import
} // namespace arp

#endif
