#include "session_auth.h"
#include "session_dialog.h"
#include "store.h"
#include "studio_i18n.h"
#include "studio_style.h"
#include "studio_ui.h"

#include <QAction>
#include <QApplication>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWidget>

namespace arp {
namespace studio {

class LoginDemo : public QWidget {
    Q_OBJECT
public:
    LoginDemo()
        : QWidget(nullptr),
          m_store(nullptr),
          m_login(nullptr),
          m_session(nullptr) {
        setWindowTitle(StudioUi::tr("登录"));
        m_store = new StudioStore(this);
        QString error;
        m_store->loadInitial(&error);

        QMenuBar* bar = new QMenuBar(this);
        QMenu* fileMenu = bar->addMenu(StudioUi::tr("文件"));
        fileMenu->setObjectName(QString::fromLatin1("menu.file"));
        QAction* loginAction = fileMenu->addAction(StudioUi::tr("登录"));
        loginAction->setObjectName(QString::fromLatin1("action.login"));
        connect(loginAction, SIGNAL(triggered()), this, SLOT(onLogin()));
        QAction* quitAction = fileMenu->addAction(StudioUi::tr("退出"));
        connect(quitAction, SIGNAL(triggered()), this, SLOT(close()));

        m_session = new QLabel(StudioUi::tr("未登录"), this);
        m_session->setObjectName(QString::fromLatin1("session.user"));
        QPushButton* loginButton = new QPushButton(StudioUi::tr("登录"), this);
        loginButton->setObjectName(QString::fromLatin1("session.login"));
        connect(loginButton, SIGNAL(clicked(bool)), this, SLOT(onLogin()));

        QHBoxLayout* row = new QHBoxLayout;
        StudioStyle::polish(row);
        row->addWidget(m_session, 1);
        row->addWidget(loginButton);

        QVBoxLayout* root = new QVBoxLayout(this);
        StudioStyle::polish(root);
        root->setMenuBar(bar);
        root->addLayout(row);
    }

private slots:
    void onLogin() {
        if (m_login == nullptr) {
            m_login = new SessionDialog(m_store, this);
            connect(m_login, SIGNAL(loginRequested()), this, SLOT(onLoginRequested()));
        }
        m_login->reload();
        const QSize hint = m_login->sizeHint();
        if (m_login->width() < hint.width() || m_login->height() < hint.height()) {
            m_login->resize(hint);
        }
        m_login->show();
        m_login->raise();
        m_login->activateWindow();
    }

    void onLoginRequested() {
        if (m_login == nullptr) {
            return;
        }
        const QString typed = m_login->password();
        const StudioLoginResult result = authenticateUser(m_store, m_login->personName(), typed);
        m_login->clearSecret();
        if (!result.accepted) {
            QMessageBox box(this);
            box.setIcon(QMessageBox::Warning);
            box.setWindowTitle(StudioUi::tr("登录"));
            box.setText(result.error.isEmpty() ? StudioUi::tr("登录失败") : result.error);
            box.addButton(StudioUi::tr("确定"), QMessageBox::AcceptRole);
            box.exec();
            return;
        }
        noteLogin(m_store, result);
        if (m_session != nullptr) {
            m_session->setText(StudioUi::tr("当前用户 %1").arg(result.personName));
        }
        m_login->hide();
    }

private:
    StudioStore* m_store;
    SessionDialog* m_login;
    QLabel* m_session;
};

}  // namespace studio
}  // namespace arp

#include "login_demo.moc"

namespace studio = arp::studio;

int main(int argc, char** argv) {
#if QT_VERSION >= QT_VERSION_CHECK(5, 6, 0)
    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
#endif
#if QT_VERSION >= QT_VERSION_CHECK(5, 1, 0)
    QApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
#endif
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QLatin1String("arp3000"));
    QCoreApplication::setApplicationName(QLatin1String("studio"));
    studio::StudioStyle::apply(&app);
    studio::StudioI18n::install(&app);
    if (studio::StudioI18n::instance() != nullptr) {
        studio::StudioI18n::instance()->setLanguage(QLatin1String("zh_CN"));
    }
    studio::LoginDemo demo;
    demo.resize(demo.sizeHint().expandedTo(QSize(420, 160)));
    demo.show();
    return app.exec();
}
