/*
 * arp_import_wizard_check：导入向导「加载示例」的自检。离屏运行，不弹窗。
 * 核对：系统临时目录指到一个空目录后，加载示例（加载两次）不新增任何文件；
 * 路径框显示「内置示例」，不是资源路径或临时路径；预览和映射有行，校验有结论。
 * 用法：arp_import_wizard_check [--help | --version]
 */

#include "import_wizard.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QLineEdit>
#include <QList>
#include <QMetaObject>
#include <QTableView>
#include <QTemporaryDir>
#include <QTextEdit>
#include <QWizardPage>

#include <cstdio>
#include <cstring>

namespace {

const char kProgram[] = "arp_import_wizard_check";
const char kVersionText[] = "arp_import_wizard_check 1.0";
const char kSampleResource[] = ":/import/samples/demo_points.csv";

int g_checks = 0;
int g_failures = 0;

void expect(bool condition, const char *what)
{
    ++g_checks;
    if (!condition) {
        std::fprintf(stderr, "%s: FAIL %s\n", kProgram, what);
        ++g_failures;
    }
}

int entryCount(const QString &path)
{
    return QDir(path)
        .entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System)
        .size();
}

}  // namespace

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--help") == 0) {
            std::printf("用法: %s\n核对导入向导的「加载示例」：不留临时文件，映射与校验照常。\n", kProgram);
            return 0;
        }
        if (std::strcmp(argv[i], "--version") == 0) {
            std::printf("%s\n", kVersionText);
            return 0;
        }
    }

    QApplication app(argc, argv);

    // 系统临时目录指到一个空目录：加载示例若留下文件，这里一定数得到。
    QTemporaryDir scratch;
    expect(scratch.isValid(), "临时目录可用");
    const QByteArray scratchBytes = scratch.path().toUtf8();
    qputenv("TMPDIR", scratchBytes);
    qputenv("TMP", scratchBytes);
    qputenv("TEMP", scratchBytes);
    expect(QDir(QDir::tempPath()).canonicalPath() == QDir(scratch.path()).canonicalPath(),
           "系统临时目录已指到空目录");

    const int before = entryCount(QDir::tempPath());
    {
        arp::import::ImportWizard wizard;
        // 资源不在时加载示例会弹窗，这里先看见资源，没有才跳过加载，免得卡住。
        expect(QFile::exists(QString::fromLatin1(kSampleResource)), "内置示例资源已注册");
        if (g_failures == 0) {
            wizard.onLoadSample();
            expect(entryCount(QDir::tempPath()) == before, "加载示例后临时目录没有新增文件");
            wizard.onLoadSample();
            expect(entryCount(QDir::tempPath()) == before, "再加载一次示例，临时目录仍没有新增文件");

            QLineEdit *path = wizard.page(1)->findChild<QLineEdit *>();
            expect(path != nullptr && path->text() == QStringLiteral("内置示例"),
                   "路径框显示「内置示例」，不是资源路径或临时路径");

            QTableView *preview = wizard.page(2)->findChild<QTableView *>();
            expect(preview != nullptr && preview->model() != nullptr && preview->model()->rowCount() > 0,
                   "预览有行");
            QTableView *mapping = wizard.page(3)->findChild<QTableView *>();
            expect(mapping != nullptr && mapping->model() != nullptr && mapping->model()->rowCount() > 0,
                   "映射有行");

            QTextEdit *validation = wizard.page(3)->findChild<QTextEdit *>();
            QMetaObject::invokeMethod(&wizard, "onValidateMapping");
            const bool passed = validation != nullptr && validation->objectName() == QStringLiteral("statusOk")
                                && validation->toPlainText().startsWith(QStringLiteral("校验通过"));
            if (!passed && validation != nullptr) {
                std::fprintf(stderr, "%s: 校验结论：%s\n", kProgram, validation->toPlainText().toUtf8().constData());
            }
            expect(passed, "校验通过");
        }
    }

    if (g_failures > 0) {
        std::fprintf(stderr, "%s: %d 项失败，共 %d 项\n", kProgram, g_failures, g_checks);
        return 1;
    }
    std::printf("%s: %d 项核对通过\n", kProgram, g_checks);
    return 0;
}
