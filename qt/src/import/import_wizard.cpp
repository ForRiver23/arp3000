#include "import_wizard.h"
#include "import_wizard_pages.h"
#include "csv_parser.h"
#include "excel_parser.h"
#include "scl_parser.h"
#include "mapping_validator.h"

#include <QApplication>
#include <QComboBox>
#include <QLabel>
#include <QProgressBar>
#include <QFile>
#include <QFileDialog>
#include <QFontMetrics>
#include <QLineEdit>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QResource>
#include <QStandardPaths>
#include <QTableView>
#include <QTextEdit>
#include <QTextStream>

// 资源随静态库 arp_import 进来，链接它的程序不显式注册就找不到内置示例。
// Q_INIT_RESOURCE 必须在全局命名空间里展开，所以放在这里。
static void initImportResources()
{
    Q_INIT_RESOURCE(import_resources);
}

namespace arp {
namespace import {

namespace {

// 内置示例的资源路径。直接读资源，不复制到临时文件：复制的话每加载一次就留下一个临时文件。
const char kSampleResource[] = ":/import/samples/demo_points.csv";

}  // namespace

ImportWizard::ImportWizard(QWidget *parent)
    : QWizard(parent)
    , workerController_(&session_, this)
    , previewView_(0)
    , mappingView_(0)
    , validationView_(0)
    , progressBar_(0)
    , statusLabel_(0)
    , cancelButton_(0)
    , formatCombo_(0)
    , pathEdit_(0)
    , sampleShown_(false)
{
    initImportResources();
    setObjectName(QStringLiteral("importWizard"));
    setWindowTitle(tr("外部工程导入"));
    setOption(QWizard::IndependentPages, false);
    setWizardStyle(QWizard::ClassicStyle);
    const QFontMetrics metrics(font());
    setMinimumSize(metrics.averageCharWidth() * 100, metrics.height() * 30);

    addPage(importWizardCreateFormatPage(this));
    addPage(importWizardCreateFilePage(this, &pathEdit_));
    addPage(importWizardCreatePreviewPage(this, &previewView_));
    addPage(importWizardCreateMappingPage(this, &mappingView_, &validationView_));
    addPage(importWizardCreateCommitPage(this, &progressBar_, &statusLabel_, &cancelButton_));

    previewView_->setModel(&previewModel_);
    mappingView_->setModel(&mappingModel_);
    mappingModel_.setMapper(&mapper_);

    connect(this, SIGNAL(currentIdChanged(int)), this, SLOT(onValidateMapping()));
    connect(&workerController_, SIGNAL(finished(bool,QString)), this, SLOT(onImportFinished(bool,QString)));
    connect(&workerController_, SIGNAL(progress(int,int,QString)), this, SLOT(onImportProgress(int,int,QString)));
}

ImportWizard::~ImportWizard()
{
    workerController_.cancel();
}

ImportSession *ImportWizard::session()
{
    return &session_;
}

void ImportWizard::reloadPreview()
{
    previewModel_.setDocument(document_);
    mapper_.setSourceColumns(document_.sourceColumns());
    mapper_.suggestDefaults(AllowedTable::RtAnalog);
    mappingModel_.setMapper(&mapper_);
}

bool ImportWizard::loadSelectedFile(QString *errorMessage)
{
    if (pathEdit_ == 0) {
        return false;
    }
    const QString shown = pathEdit_->text().trimmed();
    const bool useSample = sampleShown_ && shown == tr("内置示例");
    const QString path = useSample ? QString::fromLatin1(kSampleResource) : shown;
    if (path.isEmpty()) {
        if (errorMessage != 0) {
            *errorMessage = tr("请先选择文件");
        }
        return false;
    }

    QWidget *fmtPage = page(0);
    QComboBox *combo = fmtPage->findChild<QComboBox *>(QStringLiteral("formatCombo"));
    ImportSourceKind kind = ImportSourceKind::Csv;
    if (combo != 0) {
        kind = static_cast<ImportSourceKind>(combo->itemData(combo->currentIndex()).toInt());
    }

    document_.clearRows();
    bool ok = false;
    if (kind == ImportSourceKind::Csv) {
        ok = CsvParser::parseFile(path, &document_, errorMessage);
    } else if (kind == ImportSourceKind::Excel) {
        ok = ExcelParser::parseFile(path, &document_, errorMessage);
    } else if (kind == ImportSourceKind::Icd || kind == ImportSourceKind::Cid) {
        ok = SclParser::parseFile(path, &document_, errorMessage);
    }
    if (ok) {
        reloadPreview();
    }
    return ok;
}

void ImportWizard::setValidationText(const QString &text, const QString &objectName)
{
    if (validationView_ == 0) {
        return;
    }
    validationView_->setPlainText(text);
    validationView_->setObjectName(objectName);
}

void ImportWizard::onBrowseFile()
{
    const QString path = QFileDialog::getOpenFileName(
        this,
        tr("选择导入文件"),
        QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
        tr("数据文件 (*.csv *.txt *.xlsx *.icd *.cid);;所有文件 (*.*)"));
    if (path.isEmpty()) {
        return;
    }
    sampleShown_ = false;
    if (pathEdit_ != 0) {
        pathEdit_->setText(path);
    }
    QString error;
    if (!loadSelectedFile(&error)) {
        QMessageBox::warning(this, tr("解析失败"), error);
    }
}

void ImportWizard::onLoadSample()
{
    if (pathEdit_ == 0) {
        return;
    }
    if (!QFile::exists(QString::fromLatin1(kSampleResource))) {
        QMessageBox::warning(this, tr("示例"), tr("无法加载内置示例"));
        return;
    }
    pathEdit_->setText(tr("内置示例"));
    sampleShown_ = true;
    QString error;
    if (!loadSelectedFile(&error)) {
        QMessageBox::warning(this, tr("解析失败"), error);
    } else {
        for (int i = 0; i < 2; ++i) {
            next();
        }
    }
}

void ImportWizard::onValidateMapping()
{
    if (document_.rows().isEmpty()) {
        QString error;
        loadSelectedFile(&error);
    }
    const MappingValidationResult result = MappingValidator::validate(document_, mapper_);
    QString text;
    if (result.ok) {
        text = tr("校验通过。\n");
        setValidationText(text, QStringLiteral("statusOk"));
    } else {
        text = tr("校验失败：\n") + result.errors.join(QLatin1Char('\n'));
        setValidationText(text, QStringLiteral("statusError"));
    }
    if (!result.warnings.isEmpty()) {
        text += tr("\n提示：\n") + result.warnings.join(QLatin1Char('\n'));
        setValidationText(text, QStringLiteral("statusWarn"));
    }
}

void ImportWizard::onStartImport()
{
    const MappingValidationResult result = MappingValidator::validate(document_, mapper_);
    if (!result.ok) {
        QMessageBox::warning(this, tr("校验"), result.errors.join(QLatin1Char('\n')));
        return;
    }
    if (progressBar_ != 0) {
        progressBar_->setValue(0);
    }
    if (statusLabel_ != 0) {
        statusLabel_->setText(tr("导入进行中…"));
    }
    // 写进库的是按映射页改过列名的行，与校验看到的一致。
    workerController_.start(mapper_.mapDocument(document_, nullptr));
}

void ImportWizard::onCancelImport()
{
    workerController_.cancel();
    if (statusLabel_ != 0) {
        statusLabel_->setText(tr("已请求取消"));
    }
}

void ImportWizard::onImportFinished(bool ok, const QString &message)
{
    if (statusLabel_ != 0) {
        statusLabel_->setText(message);
        statusLabel_->setObjectName(ok ? QStringLiteral("statusOk") : QStringLiteral("statusError"));
    }
    if (progressBar_ != 0 && ok) {
        progressBar_->setValue(100);
    }
    if (!ok) {
        QMessageBox::warning(this, tr("导入"), message);
    } else {
        QMessageBox::information(
            this,
            tr("导入"),
            tr("%1\n配置版本：%2").arg(message).arg(session_.versionSync()->currentVersion()));
    }
}

void ImportWizard::onImportProgress(int current, int total, const QString &message)
{
    if (progressBar_ != 0 && total > 0) {
        progressBar_->setMaximum(total);
        progressBar_->setValue(current);
    }
    if (statusLabel_ != 0) {
        statusLabel_->setText(message);
    }
}

void ImportWizard::onFormatChanged(int index)
{
    Q_UNUSED(index);
}

int ImportWizard::runStandaloneDemo(int argc, char *argv[])
{
    QApplication app(argc, argv);
    const QStringList args = app.arguments();
    for (int i = 1; i < args.size(); ++i) {
        if (args.at(i) == QLatin1String("--help") || args.at(i) == QLatin1String("-h")) {
            QTextStream out(stdout);
            out.setCodec("UTF-8");
            out << QStringLiteral("用法：arp_import_demo [--help] [--version]\n"
                                  "外部工程导入向导独立演示窗口。\n"
                                  "  --help     显示本帮助并退出\n"
                                  "  --version  显示版本号并退出\n");
            return 0;
        }
        if (args.at(i) == QLatin1String("--version") || args.at(i) == QLatin1String("-v")) {
            QTextStream out(stdout);
            out.setCodec("UTF-8");
            out << QStringLiteral("arp_import_demo 0.1.0\n");
            return 0;
        }
    }
    ImportWizard wizard;
    wizard.onLoadSample();
    wizard.show();
    return app.exec();
}

} // namespace import
} // namespace arp
