#include "import_wizard_pages.h"
#include "import_wizard.h"
#include "import_document.h"

#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QTableView>
#include <QTextEdit>
#include <QVBoxLayout>
#include <QWizardPage>

namespace arp {
namespace import {

QWizardPage *importWizardCreateFormatPage(ImportWizard *wizard)
{
    QWizardPage *page = new QWizardPage();
    page->setTitle(wizard->tr("选择导入格式"));
    page->setSubTitle(wizard->tr("支持 CSV、Excel（另存为 CSV 后导入）、ICD、CID"));
    QVBoxLayout *layout = new QVBoxLayout(page);
    QLabel *title = new QLabel(wizard->tr("外部工程导入向导"), page);
    title->setObjectName(QStringLiteral("importTitle"));
    layout->addWidget(title);

    QComboBox *combo = new QComboBox(page);
    combo->setObjectName(QStringLiteral("formatCombo"));
    combo->addItem(wizard->tr("CSV 点表"), static_cast<int>(ImportSourceKind::Csv));
    combo->addItem(wizard->tr("Excel / CSV"), static_cast<int>(ImportSourceKind::Excel));
    combo->addItem(wizard->tr("ICD"), static_cast<int>(ImportSourceKind::Icd));
    combo->addItem(wizard->tr("CID"), static_cast<int>(ImportSourceKind::Cid));
    layout->addWidget(combo);

    QObject::connect(combo, SIGNAL(currentIndexChanged(int)), wizard, SLOT(onFormatChanged(int)));
    return page;
}

QWizardPage *importWizardCreateFilePage(ImportWizard *wizard, QLineEdit **pathOut)
{
    QWizardPage *page = new QWizardPage();
    page->setTitle(wizard->tr("选择文件"));
    page->setSubTitle(wizard->tr("可浏览本地文件或加载内置示例"));

    QGridLayout *grid = new QGridLayout(page);
    QLineEdit *pathEdit = new QLineEdit(page);
    QPushButton *browse = new QPushButton(wizard->tr("浏览…"), page);
    QPushButton *sample = new QPushButton(wizard->tr("加载示例"), page);
    browse->setObjectName(QStringLiteral("primaryButton"));
    sample->setObjectName(QStringLiteral("primaryButton"));

    grid->addWidget(new QLabel(wizard->tr("路径"), page), 0, 0);
    grid->addWidget(pathEdit, 0, 1);
    grid->addWidget(browse, 0, 2);

    QHBoxLayout *row = new QHBoxLayout();
    row->addWidget(sample);
    row->addStretch(1);
    grid->addLayout(row, 1, 1);

    QObject::connect(browse, SIGNAL(clicked()), wizard, SLOT(onBrowseFile()));
    QObject::connect(sample, SIGNAL(clicked()), wizard, SLOT(onLoadSample()));

    if (pathOut != 0) {
        *pathOut = pathEdit;
    }
    return page;
}

QWizardPage *importWizardCreatePreviewPage(ImportWizard *wizard, QTableView **previewOut)
{
    QWizardPage *page = new QWizardPage();
    page->setTitle(wizard->tr("数据预览"));
    page->setSubTitle(wizard->tr("确认解析结果后继续映射"));

    QVBoxLayout *layout = new QVBoxLayout(page);
    QTableView *view = new QTableView(page);
    view->setAlternatingRowColors(true);
    view->horizontalHeader()->setStretchLastSection(true);
    layout->addWidget(view);

    if (previewOut != 0) {
        *previewOut = view;
    }
    return page;
}

QWizardPage *importWizardCreateMappingPage(ImportWizard *wizard, QTableView **mappingOut, QTextEdit **validationOut)
{
    QWizardPage *page = new QWizardPage();
    page->setTitle(wizard->tr("列映射与校验"));
    page->setSubTitle(wizard->tr("校验通过后方可写入"));

    QVBoxLayout *layout = new QVBoxLayout(page);
    QTableView *mapping = new QTableView(page);
    mapping->setAlternatingRowColors(true);
    layout->addWidget(mapping);

    // 导入工具面向配置人员，提示里可以写库的列名（用户 2026-11-17 同意）。
    QLabel *hint = new QLabel(
        wizard->tr("目标列填库里的列名；填 SIGNALID、SIGNALNAME 时按每行所去的表换成"
                   "该表的编号列、名称列（遥测 YCSIGNALID、YCSIGNALNAME，遥信 YXSIGNALID……）；"
                   "清空目标列表示这一列不导入。"),
        page);
    hint->setWordWrap(true);
    layout->addWidget(hint);

    QPushButton *validate = new QPushButton(wizard->tr("校验映射"), page);
    validate->setObjectName(QStringLiteral("primaryButton"));
    layout->addWidget(validate);

    QTextEdit *validation = new QTextEdit(page);
    validation->setReadOnly(true);
    validation->setMinimumHeight(120);
    layout->addWidget(validation);

    QObject::connect(validate, SIGNAL(clicked()), wizard, SLOT(onValidateMapping()));

    if (mappingOut != 0) {
        *mappingOut = mapping;
    }
    if (validationOut != 0) {
        *validationOut = validation;
    }
    return page;
}

QWizardPage *importWizardCreateCommitPage(
    ImportWizard *wizard,
    QProgressBar **progressOut,
    QLabel **statusOut,
    QPushButton **cancelOut)
{
    QWizardPage *page = new QWizardPage();
    page->setTitle(wizard->tr("写入配置库"));
    page->setSubTitle(wizard->tr("同步到数据库，失败时自动回滚"));

    QVBoxLayout *layout = new QVBoxLayout(page);
    QProgressBar *progress = new QProgressBar(page);
    progress->setObjectName(QStringLiteral("importProgress"));
    progress->setRange(0, 100);
    layout->addWidget(progress);

    QLabel *status = new QLabel(wizard->tr("就绪"), page);
    layout->addWidget(status);

    QHBoxLayout *buttons = new QHBoxLayout();
    QPushButton *start = new QPushButton(wizard->tr("开始导入"), page);
    QPushButton *cancel = new QPushButton(wizard->tr("取消"), page);
    start->setObjectName(QStringLiteral("primaryButton"));
    cancel->setObjectName(QStringLiteral("dangerButton"));
    buttons->addWidget(start);
    buttons->addWidget(cancel);
    buttons->addStretch(1);
    layout->addLayout(buttons);

    QObject::connect(start, SIGNAL(clicked()), wizard, SLOT(onStartImport()));
    QObject::connect(cancel, SIGNAL(clicked()), wizard, SLOT(onCancelImport()));

    if (progressOut != 0) {
        *progressOut = progress;
    }
    if (statusOut != 0) {
        *statusOut = status;
    }
    if (cancelOut != 0) {
        *cancelOut = cancel;
    }
    return page;
}

} // namespace import
} // namespace arp
