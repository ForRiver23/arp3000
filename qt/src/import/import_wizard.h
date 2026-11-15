#ifndef ARP_IMPORT_WIZARD_H
#define ARP_IMPORT_WIZARD_H

#include "column_mapper.h"
#include "import_document.h"
#include "import_session.h"
#include "import_worker.h"
#include "mapping_table_model.h"
#include "preview_table_model.h"

#include <QWizard>

class QLabel;
class QComboBox;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QTableView;
class QTextEdit;

namespace arp {
namespace import {

class ImportWizard : public QWizard {
    Q_OBJECT

public:
    explicit ImportWizard(QWidget *parent = 0);
    ~ImportWizard();

    ImportSession *session();

    static int runStandaloneDemo(int argc, char *argv[]);

public slots:
    void onBrowseFile();
    void onLoadSample();

private slots:
    void onValidateMapping();
    void onStartImport();
    void onCancelImport();
    void onImportFinished(bool ok, const QString &message);
    void onImportProgress(int current, int total, const QString &message);
    void onFormatChanged(int index);

private:
    void reloadPreview();
    bool loadSelectedFile(QString *errorMessage);
    void setValidationText(const QString &text, const QString &objectName);

    ImportSession session_;
    ImportDocument document_;
    ColumnMapper mapper_;
    ImportWorkerController workerController_;

    PreviewTableModel previewModel_;
    MappingTableModel mappingModel_;

    QTableView *previewView_;
    QTableView *mappingView_;
    QTextEdit *validationView_;
    QProgressBar *progressBar_;
    QLabel *statusLabel_;
    QPushButton *cancelButton_;
    QComboBox *formatCombo_;
    QLineEdit *pathEdit_;
    // 路径框现在显示的是「内置示例」这几个字：为真时读内置资源，而不是把框里的文字当路径。
    bool sampleShown_;
};

} // namespace import
} // namespace arp

#endif
