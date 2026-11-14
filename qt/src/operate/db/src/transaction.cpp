#include "arp/db/transaction.h"

#include "arp/db/database.h"

#include <QString>

namespace arp {
namespace db {

Transaction::Transaction(Database *database)
    : m_database(database)
    , m_active(false) {
}

/* 析构时还没提交就回滚；回滚的错误这里无处可报，连接关闭时驱动也会再回滚一次。 */
Transaction::~Transaction() {
    if (m_active && m_database != nullptr) {
        QString ignored;
        m_database->rollbackTransaction(&ignored);
    }
}

bool Transaction::begin(QString *errorMessage) {
    if (m_database == nullptr) {
        if (errorMessage != nullptr) {
            *errorMessage = QString::fromUtf8("开始事务失败: 没有数据库连接");
        }
        return false;
    }
    if (m_active) {
        if (errorMessage != nullptr) {
            *errorMessage = QString::fromUtf8("开始事务失败: 事务已经开始，不支持嵌套");
        }
        return false;
    }
    m_active = m_database->beginTransaction(errorMessage);
    return m_active;
}

bool Transaction::commit(QString *errorMessage) {
    if (!m_active || m_database == nullptr) {
        if (errorMessage != nullptr) {
            *errorMessage = QString::fromUtf8("提交事务失败: 没有进行中的事务");
        }
        return false;
    }
    m_active = false;
    return m_database->commitTransaction(errorMessage);
}

bool Transaction::rollback(QString *errorMessage) {
    if (!m_active || m_database == nullptr) {
        if (errorMessage != nullptr) {
            *errorMessage = QString::fromUtf8("回滚事务失败: 没有进行中的事务");
        }
        return false;
    }
    m_active = false;
    return m_database->rollbackTransaction(errorMessage);
}

bool Transaction::isActive() const {
    return m_active && m_database != nullptr && m_database->inTransaction();
}

}  // namespace db
}  // namespace arp
