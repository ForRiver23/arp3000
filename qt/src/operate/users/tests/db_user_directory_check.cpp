/* 数据库用户目录自检：经 arp_db_sqlite 在临时库上建表、写合成用户，核对角色映射和口令比对。
 * 用法：arp_operate_users_check <arp_db_sqlite 驱动路径> <01_schema.sql>
 * 用户和组都是合成的；口令只用测试值，不对应任何现场用户。 */

#include "arp/operate/db_user_directory.h"

#include "arp/db/database.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QIODevice>
#include <QList>
#include <QString>

#include <cstdio>

namespace {

int g_failed = 0;

void expect(bool ok, const char *name) {
    if (!ok) {
        std::fprintf(stderr, "失败: %s\n", name);
        ++g_failed;
    }
}

void expectStep(bool ok, const char *name, const QString &error) {
    if (!ok && !error.isEmpty()) {
        std::fprintf(stderr, "%s\n", error.toUtf8().constData());
    }
    expect(ok, name);
}

/* 合成用户组：ID、名称、超级组、操作、监视。 */
bool addGroup(arp::db::Database &db, int id, const QString &name, int superGroup, int allowOper,
              int allowMon, QString *error) {
    QList<arp::DbParam> params;
    params << arp::DbParam::integerParam(id) << arp::DbParam::text(name)
           << arp::DbParam::integerParam(superGroup) << arp::DbParam::integerParam(allowOper)
           << arp::DbParam::integerParam(allowMon);
    return db.execParams(QString::fromLatin1("INSERT INTO \"CFGSYSUSERGROUP\" (\"ID\", \"USERGROUPNAME\", "
                                             "\"SUPERUSERGROUP\", \"ALLOWOPER\", \"ALLOWMON\") "
                                             "VALUES (?, ?, ?, ?, ?)"),
                         params, error);
}

/* 合成用户：口令为 NULL 时表示库里没有口令。 */
bool addUser(arp::db::Database &db, int id, const QString &name, int group, const QString &password,
             QString *error) {
    QList<arp::DbParam> params;
    params << arp::DbParam::integerParam(id) << arp::DbParam::text(name)
           << arp::DbParam::integerParam(group) << arp::DbParam::integerParam(0)
           << (password.isEmpty() ? arp::DbParam::nullParam() : arp::DbParam::text(password));
    return db.execParams(QString::fromLatin1("INSERT INTO \"CFGSYSUSER\" (\"PERSONID\", \"PERSONNAME\", "
                                             "\"USERGROUPID\", \"USERAUTHORITY\", \"PASSWORD\") "
                                             "VALUES (?, ?, ?, ?, ?)"),
                         params, error);
}

/* 测试口令：只在这里出现，检查错误信息时用来确认没有带回。 */
const char kTestPassword[] = "合成口令-2";

}  // namespace

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments();
    if (args.contains(QLatin1String("--help"))) {
        std::printf("用法: arp_operate_users_check <arp_db_sqlite 驱动路径> <01_schema.sql>\n");
        return 0;
    }
    if (args.size() < 3) {
        std::fprintf(stderr, "用法: arp_operate_users_check <arp_db_sqlite 驱动路径> <01_schema.sql>\n");
        return 2;
    }
    const QString driverPath = args.at(1);
    const QString schemaPath = args.at(2);
    const QString base = QDir::tempPath() + QLatin1String("/arp-operate-users-")
        + QString::number(QCoreApplication::applicationPid());
    const QString dbPath = base + QLatin1String(".db");
    const QString iniPath = base + QLatin1String(".ini");
    QFile::remove(dbPath);
    QFile::remove(iniPath);

    QFile ini(iniPath);
    if (!ini.open(QIODevice::WriteOnly)) {
        std::fprintf(stderr, "无法写入临时配置\n");
        return 1;
    }
    ini.write(QString::fromLatin1("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                  .arg(driverPath, dbPath)
                  .toUtf8());
    ini.close();

    QString error;
    arp::db::Database db;
    expectStep(db.loadFromIni(iniPath, &error) && db.open(&error), "打开临时库", error);
    int statements = 0;
    expectStep(db.execScript(schemaPath, &statements, &error), "建库", error);

    expectStep(addGroup(db, 1, QString::fromUtf8("合成维护组"), 1, 1, 1, &error), "写入维护组", error);
    expectStep(addGroup(db, 2, QString::fromUtf8("合成操作组"), 0, 1, 1, &error), "写入操作组", error);
    expectStep(addGroup(db, 3, QString::fromUtf8("合成监视组"), 0, 0, 1, &error), "写入监视组", error);
    expectStep(addGroup(db, 4, QString::fromUtf8("合成停用组"), 0, 0, 0, &error), "写入停用组", error);
    expectStep(addUser(db, 1, QString::fromUtf8("合成维护员"), 1, QString::fromUtf8("合成口令-1"), &error),
               "写入维护员", error);
    expectStep(addUser(db, 2, QString::fromUtf8("合成操作员"), 2, QString::fromUtf8(kTestPassword), &error),
               "写入操作员", error);
    expectStep(addUser(db, 3, QString::fromUtf8("合成监视员"), 3, QString::fromUtf8("合成口令-3"), &error),
               "写入监视员", error);
    expectStep(addUser(db, 4, QString::fromUtf8("合成停用员"), 4, QString::fromUtf8("合成口令-4"), &error),
               "写入停用员", error);
    expectStep(addUser(db, 5, QString::fromUtf8("合成空口令员"), 2, QString(), &error),
               "写入空口令员", error);

    arp::operate::DbUserDirectory directory(&db);
    arp::ui::Role role = arp::ui::Role::Anonymous;
    QString message;

    expect(directory.authenticate(QString::fromUtf8("合成维护员"), QString::fromUtf8("合成口令-1"), &role, &message)
               && role == arp::ui::Role::Maintenance && message.isEmpty(),
           "维护员按口令登录，角色为维护");
    expect(directory.authenticate(QString::fromUtf8("合成操作员"), QString::fromUtf8(kTestPassword), &role, &message)
               && role == arp::ui::Role::Operator,
           "操作员按口令登录，角色为值班员");
    expect(directory.authenticate(QString::fromUtf8("合成监视员"), QString::fromUtf8("合成口令-3"), &role, &message)
               && role == arp::ui::Role::Monitor,
           "监视员按口令登录，角色为监视");

    role = arp::ui::Role::Anonymous;
    expect(!directory.authenticate(QString::fromUtf8("合成操作员"), QString::fromUtf8("错误的口令"), &role, &message)
               && message == QString::fromUtf8("用户名或口令错误") && role == arp::ui::Role::Anonymous,
           "口令错误：只说用户名或口令错误，角色不变");
    expect(!directory.authenticate(QString::fromUtf8("不存在的人"), QString::fromUtf8("合成口令-1"), &role, &message)
               && message == QString::fromUtf8("用户名或口令错误"),
           "用户不存在：同样只说用户名或口令错误");
    expect(!directory.authenticate(QString::fromUtf8("合成空口令员"), QString(), &role, &message)
               && message == QString::fromUtf8("用户名或口令错误"),
           "库里没有口令：空口令也不能登录");
    expect(!directory.authenticate(QString::fromUtf8("合成停用员"), QString::fromUtf8("合成口令-4"), &role, &message)
               && message.contains(QString::fromUtf8("停用")),
           "停用的用户（两项权限都没有）不能登录");
    expect(!directory.authenticate(QString(), QString(), &role, &message)
               && message == QString::fromUtf8("用户名或口令错误"),
           "空用户名直接拒绝");

    /* 任何错误信息都不能带回口令或库里的口令。 */
    expect(!message.contains(QString::fromUtf8("合成口令")) && !message.contains(QString::fromUtf8(kTestPassword)),
           "错误信息不带口令");

    const QList<arp::ui::UserRecord> list = directory.users();
    expect(list.size() == 3, "能登录的用户有 3 个（维护员、操作员、监视员；停用员和空口令员不列出）");
    if (list.size() == 3) {
        expect(list.at(0).name == QString::fromUtf8("合成维护员") && list.at(0).role == arp::ui::Role::Maintenance,
               "列表第一项是维护员");
        expect(list.at(1).role == arp::ui::Role::Operator, "列表第二项是值班员");
        expect(list.at(2).role == arp::ui::Role::Monitor && list.at(2).passwordRequired,
               "列表第三项是监视员，需要口令");
    }

    arp::operate::DbUserDirectory sampleDir(&db, true);
    const QList<arp::ui::UserRecord> sampleList = sampleDir.users();
    expect(sampleList.size() == 4 && !sampleList.at(3).passwordRequired,
           "示例库模式列出空口令用户并标记无需口令");
    role = arp::ui::Role::Anonymous;
    expect(sampleDir.authenticate(QString::fromUtf8("合成空口令员"), QString(), &role, &message)
               && role == arp::ui::Role::Operator,
           "示例库模式允许空口令用户以空串登录");
    expect(!sampleDir.authenticate(QString::fromUtf8("合成空口令员"), QString::fromUtf8("非空"), &role, &message),
           "示例库模式拒绝空口令用户使用非空口令");
    expect(!sampleDir.authenticate(QString::fromUtf8("合成操作员"), QString(), &role, &message),
           "示例库模式下设了口令的用户仍须输入正确口令");

    db.close();
    QFile::remove(dbPath);
    QFile::remove(iniPath);

    if (g_failed == 0) {
        std::printf("DB_USER_DIRECTORY_CHECK_OK\n");
        return 0;
    }
    std::fprintf(stderr, "数据库用户目录自检失败 %d 项\n", g_failed);
    return 1;
}
