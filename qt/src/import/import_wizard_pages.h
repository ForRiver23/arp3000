#ifndef ARP_IMPORT_WIZARD_PAGES_H
#define ARP_IMPORT_WIZARD_PAGES_H

class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QTableView;
class QTextEdit;
class QWizardPage;

namespace arp {
namespace import {

class ImportWizard;

QWizardPage *importWizardCreateFormatPage(ImportWizard *wizard);
QWizardPage *importWizardCreateFilePage(ImportWizard *wizard, QLineEdit **pathOut);
QWizardPage *importWizardCreatePreviewPage(ImportWizard *wizard, QTableView **previewOut);
QWizardPage *importWizardCreateMappingPage(ImportWizard *wizard, QTableView **mappingOut, QTextEdit **validationOut);
QWizardPage *importWizardCreateCommitPage(
    ImportWizard *wizard,
    QProgressBar **progressOut,
    QLabel **statusOut,
    QPushButton **cancelOut);

} // namespace import
} // namespace arp

#endif
