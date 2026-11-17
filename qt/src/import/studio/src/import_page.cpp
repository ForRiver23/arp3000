#include "arp/import/register_studio.h"

#include "arp/studio/config_page.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_registry.h"
#include "arp/studio/studio_store.h"
#include "import_wizard.h"

#include <QCoreApplication>
#include <QVBoxLayout>

namespace arp {
namespace import {

namespace {

QString trImport(const char *text) {
    return QCoreApplication::translate("arp::import::ImportPage", text);
}

/* 导入向导嵌成文档页。接库时写入走组态工具的配置库连接；导入完成后重读缓存，各页跟着刷新。 */
class ImportPage : public arp::studio::ConfigPage {
public:
    ImportPage(arp::studio::StudioContext *context, QWidget *parent)
        : ConfigPage(parent), m_context(context), m_wizard(new ImportWizard(this)) {
        setObjectName(QStringLiteral("page.maint.import"));
        m_wizard->setWindowFlags(Qt::Widget);
        m_wizard->setOption(QWizard::NoCancelButton, true);
        QVBoxLayout *root = new QVBoxLayout(this);
        root->setContentsMargins(0, 0, 0, 0);
        root->addWidget(m_wizard);
        if (context->database() != nullptr) {
            QString error;
            if (!m_wizard->session()->connectDb(context->database(), &error)) {
                context->report(arp::studio::MessageLevel::Error, trImport("数据导入"), error, pageKey());
            }
        } else {
            context->report(arp::studio::MessageLevel::Info, trImport("数据导入"),
                            trImport("没有连接配置库，导入只写进向导自己的内存库"), pageKey());
        }
        // 导入记版本时的修改人取组态工具当前登录的人（与数据库组态保存同一个）。
        connect(m_wizard, &QWizard::currentIdChanged, this, [this](int) {
            m_wizard->session()->setOperatorName(m_context->store()->operatorName());
        });
        connect(m_wizard, &QWizard::finished, this, [this](int) {
            QString error;
            if (m_context->database() != nullptr && !m_context->store()->reload(&error)) {
                m_context->report(arp::studio::MessageLevel::Error, trImport("数据导入"), error, pageKey());
            }
            /* 向导结束时 QDialog 会把自己藏起来；嵌在页里要重新显示。 */
            m_wizard->restart();
            m_wizard->show();
        });
    }

    QString pageKey() const override { return QStringLiteral("maint.import"); }
    QString pageTitle() const override { return trImport("数据导入"); }
    void setEditable(bool editable) override {
        ConfigPage::setEditable(editable);
        m_wizard->setEnabled(editable);
    }

private:
    arp::studio::StudioContext *m_context;
    ImportWizard *m_wizard;
};

}  // namespace

void registerStudio(arp::studio::StudioRegistry *registry) {
    registry->addPageFactory(QStringLiteral("maint.import"),
                             [](const QString &, arp::studio::StudioContext *context, QWidget *parent)
                                 -> arp::studio::ConfigPage * { return new ImportPage(context, parent); });
}

}  // namespace import
}  // namespace arp
