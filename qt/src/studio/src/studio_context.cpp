#include "arp/studio/studio_context.h"

#include "arp/studio/studio_store.h"
#include "arp/ui/role.h"

namespace arp {
namespace studio {

StudioContext::StudioContext(StudioStore *store, MessageLog *log, QObject *parent)
    : QObject(parent),
      m_store(store),
      m_checkStore(nullptr),
      m_log(log),
      m_origin(SessionOrigin::None) {}

StudioStore *StudioContext::store() const {
    return m_store;
}

const StudioStore *StudioContext::checkStore() const {
    return m_checkStore != nullptr ? m_checkStore : m_store;
}

void StudioContext::setCheckStore(const StudioStore *checkStore) {
    m_checkStore = checkStore;
}

arp::db::Database *StudioContext::database() const {
    return m_store == nullptr ? nullptr : m_store->database();
}

MessageLog *StudioContext::messages() const {
    return m_log;
}

const arp::ui::Session &StudioContext::session() const {
    return m_session;
}

SessionOrigin StudioContext::sessionOrigin() const {
    return m_origin;
}

void StudioContext::setSession(const arp::ui::Session &session, SessionOrigin origin) {
    m_session = session;
    m_origin = session.isLoggedIn() ? origin : SessionOrigin::None;
    /* 数据库组态保存时记进版本记录的修改人。 */
    if (m_store != nullptr) {
        m_store->setOperatorName(session.isLoggedIn() ? session.userName() : QString());
    }
    emit sessionChanged();
}

bool StudioContext::canEdit() const {
    return m_session.isLoggedIn() && m_session.allows(arp::ui::Role::Maintenance);
}

void StudioContext::report(MessageLevel level, const QString &module, const QString &text,
                           const QString &pageKey, const QString &objectKey) {
    if (m_log != nullptr) {
        m_log->append(level, module, text, pageKey, objectKey);
    }
}

void StudioContext::requestOpen(const QString &pageKey, const QString &objectKey) {
    if (!pageKey.isEmpty()) {
        emit openRequested(pageKey, objectKey);
    }
}

void StudioContext::notifyPagesChanged(const QString &keyPrefix) {
    emit pagesChanged(keyPrefix);
}

bool StudioContext::closePages(const QStringList &pageKeys, const QString &keepKey) {
    return !m_pageCloser || m_pageCloser(pageKeys, keepKey);
}

void StudioContext::setPageCloser(
    const std::function<bool(const QStringList &, const QString &)> &closer) {
    m_pageCloser = closer;
}

ConfigPage *StudioContext::findOpenPage(const QString &pageKey) const {
    return m_pageFinder ? m_pageFinder(pageKey) : nullptr;
}

void StudioContext::setPageFinder(const std::function<ConfigPage *(const QString &)> &finder) {
    m_pageFinder = finder;
}

}  // namespace studio
}  // namespace arp
