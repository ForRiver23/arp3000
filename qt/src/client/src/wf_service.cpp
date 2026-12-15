#include "wf_service.h"

#include "control_channel.h"

#include "arp/db/database.h"
#include "arp/wf/gate.h"
#include "arp/wf/integrated_checker.h"
#include "arp/wf/rule_evaluator.h"
#include "arp/wf/sign_store.h"
#include "arp/wf/state_view.h"
#include "arp/wf/ticket_runner.h"
#include "arp/wf/ticket_store.h"
#include "arp/wf/wf_config_loader.h"
#include "arp/wf/wf_convention.h"

#include <QCoreApplication>

#include <QTimer>

namespace arp {
namespace client {

namespace {

QString trService(const char *text) {
    return QCoreApplication::translate("arp::client::WfService", text);
}

}  // namespace

WfService::ModeChecker::ModeChecker(WfService *owner) : m_owner(owner) {}

void WfService::ModeChecker::check(const wf::OperationRequest &request, const wf::StateView &view,
                                   Callback done) {
    const arp::SYSINFOTABLE &sys = m_owner->m_config.sysInfo();
    const wf::WfMode mode = wf::wfModeOf(sys.ISWFEXIST, sys.WFTYPE);
    if (mode == wf::WfMode::Integrated) {
        m_owner->m_integrated->check(request, view, done);
        return;
    }
    if (mode == wf::WfMode::Device && m_owner->m_device != nullptr) {
        m_owner->m_device->check(request, view, done);
        return;
    }
    // 独立五防装置还没有厂家规约驱动：结论是五防不可用，是否允许下发由入口按闭锁和设置定。
    wf::CheckResult result;
    result.allowed = false;
    result.wfResult = wf::WfResultUnavailable;
    result.source = wf::CheckSource::Config;
    result.message = trService("没有接入五防装置");
    result.cause = result.message;
    done(result);
}

WfService::LiveGate::LiveGate(WfService *owner) : m_owner(owner) {}

void WfService::LiveGate::check(const wf::OperationRequest &request, const wf::StateView &view,
                                Callback done) {
    m_owner->refreshActiveSigns();
    m_owner->m_gate->check(request, view, done);
}

WfService::WfService(QObject *parent)
    : QObject(parent),
      m_db(nullptr),
      m_evaluator(new wf::LuaRuleEvaluator()),
      m_device(nullptr),
      m_mode(this),
      m_liveGate(this),
      m_empty(new wf::SimulatedStateView()),
      m_live(nullptr),
      m_sink(new TicketControlSink(this)),
      m_runner(nullptr),
      m_writer(nullptr),
      m_results(nullptr),
      m_session(nullptr),
      m_directory(nullptr),
      m_pendingReload(false) {
    m_integrated.reset(new wf::IntegratedChecker(&m_config, m_evaluator.get()));
    m_gate.reset(new wf::Gate(&m_config, &m_mode));
}

WfService::~WfService() {
    // 执行器先于校验器和存取拆掉，免得它在析构里还用到它们。
    m_sink->cancelControl();
    m_sink->setRunner(nullptr);
    delete m_runner;
    m_runner = nullptr;
}

bool WfService::load(db::Database *db, QString *error) {
    wf::WfTables tables;
    if (db == nullptr || !wf::WfConfigLoader().load(*db, &tables, error)) {
        return false;
    }
    m_pendingReload = false;
    setTables(tables);
    setDatabase(db);
    return true;
}

bool WfService::reloadTables(QString *error) {
    if (m_db == nullptr || !m_db->isOpen()) {
        return false;
    }
    if (m_runner != nullptr && m_runner->busy()) {
        m_pendingReload = true;
        return reloadSigns(error);
    }
    wf::WfTables tables;
    QString localError;
    QString *err = error != nullptr ? error : &localError;
    if (!wf::WfConfigLoader().load(*m_db, &tables, err)) {
        m_pendingReload = true;
        return false;
    }
    m_pendingReload = false;
    setTables(tables);
    return true;
}

void WfService::setTables(const wf::WfTables &tables) {
    m_config.reset(tables);
    emit configChanged();
    emit signsChanged();
}

void WfService::setDatabase(db::Database *db) {
    if (m_runner != nullptr && m_runner->busy()) {
        // 断库或切库时绝不静默跳过：先安全中止在途预演/执行并撤销未完成选择，再释放旧库引用。
        m_runner->abort(db == nullptr ? trService("配置库已断开，操作票已中止")
                                      : trService("配置库已切换，操作票已中止"));
    }
    // 先撤销并卸载旧执行器，再重置 TicketStore/SignStore，防止析构或切换途中访问已释放对象。
    m_sink->cancelControl();
    m_sink->setRunner(nullptr);
    delete m_runner;
    m_runner = nullptr;
    m_db = db;
    m_store.reset(db != nullptr ? new wf::TicketStore(db) : nullptr);
    m_signStore.reset(db != nullptr ? new wf::SignStore(db) : nullptr);
    rebuildRunner();
}

void WfService::rebuildRunner() {
    m_sink->setRunner(nullptr);
    delete m_runner;
    m_runner = nullptr;
    if (m_store != nullptr) {
        m_runner = new wf::TicketRunner(&m_config, m_store.get(), &m_liveGate, this);
        m_runner->setLiveView(&liveView());
        m_runner->setControlSink(m_sink);
        m_runner->setSignStore(m_signStore.get());
        m_runner->setPictureSignResolver(m_pictureSignResolver);
        connect(m_runner, &wf::TicketRunner::signsChanged, this, [this]() {
            reloadSigns();
            emit configChanged();
        });
        connect(m_runner, &wf::TicketRunner::rehearsalFinished, this,
                [this](qint64, bool, qint64, const QString &) {
                    QTimer::singleShot(0, this, [this]() { drainPendingReload(); });
                });
        connect(m_runner, &wf::TicketRunner::executionFinished, this,
                [this](qint64, bool, qint64, const QString &) {
                    QTimer::singleShot(0, this, [this]() { drainPendingReload(); });
                });
    }
    m_sink->setRunner(m_runner);
    emit runnerChanged();
}

void WfService::drainPendingReload() {
    if (!m_pendingReload || m_db == nullptr || !m_db->isOpen()) {
        return;
    }
    if (m_runner != nullptr && m_runner->busy()) {
        return;
    }
    reloadTables();
}

bool WfService::refreshActiveSigns(QString *error) {
    if (m_db == nullptr || !m_db->isOpen()) {
        return false;
    }
    QList<arp::CFGSIGNMODEL> models;
    QList<arp::HISSIGNDATA> signs;
    QString localError;
    QString *err = error != nullptr ? error : &localError;
    if (!wf::SignStore::loadModels(*m_db, &models, err) ||
        !wf::SignStore::loadActiveSigns(*m_db, &signs, err)) {
        return false;
    }
    m_config.setSignModels(models);
    m_config.setActiveSigns(signs);
    return true;
}

bool WfService::reloadSigns(QString *error) {
    const bool ok = refreshActiveSigns(error);
    emit signsChanged();
    return ok;
}

void WfService::setDeviceChecker(wf::Checker *checker) { m_device = checker; }

void WfService::setPictureSignResolver(
    const std::function<bool(qint64, QString *, qint64 *, qint64 *)> &resolver) {
    m_pictureSignResolver = resolver;
    if (m_runner != nullptr) {
        m_runner->setPictureSignResolver(resolver);
    }
}

void WfService::setLiveView(const wf::StateView *view) {
    m_live = view;
    if (m_runner != nullptr) {
        m_runner->setLiveView(&liveView());
    }
}

void WfService::setWriter(ControlCommandWriter *writer) {
    m_writer = writer;
    m_sink->setWriter(writer);
}

void WfService::setResults(ControlResultSource *results) {
    m_results = results;
    m_sink->setResults(results);
}

void WfService::setPeople(const ui::Session *session, const ui::UserDirectory *directory) {
    m_session = session;
    m_directory = directory;
}

const wf::WfConfig &WfService::config() const { return m_config; }

wf::Checker *WfService::gate() const { return const_cast<LiveGate *>(&m_liveGate); }

const wf::StateView &WfService::liveView() const { return m_live != nullptr ? *m_live : *m_empty; }

wf::TicketStore *WfService::store() const { return m_store.get(); }

wf::SignStore *WfService::signStore() const { return m_signStore.get(); }

wf::TicketRunner *WfService::runner() const { return m_runner; }

TicketControlSink *WfService::sink() const { return m_sink; }

ControlCommandWriter *WfService::writer() const { return m_writer; }

ControlResultSource *WfService::results() const { return m_results; }

const ui::Session *WfService::session() const { return m_session; }

const ui::UserDirectory *WfService::directory() const { return m_directory; }

void WfService::setReviewSubmitter(qint64 ticketId, const QString &userName) {
    if (ticketId > 0 && !userName.trimmed().isEmpty()) {
        m_reviewSubmitters.insert(ticketId, userName.trimmed());
    }
}

QString WfService::reviewSubmitter(qint64 ticketId) const {
    return m_reviewSubmitters.value(ticketId);
}

void WfService::clearReviewSubmitter(qint64 ticketId) { m_reviewSubmitters.remove(ticketId); }

bool WfService::hasWf() const { return m_config.sysInfo().ISWFEXIST != 0; }

qint64 WfService::controlOfDigital(qint64 YXSIGNALID) const {
    return m_config.controlOfDigital(YXSIGNALID);
}

QString WfService::equipName(qint64 EQUIPID) const {
    const arp::CFGEQUIP *equip = m_config.findEquip(EQUIPID);
    return equip != nullptr ? equip->EQUIPNAME : QString();
}

QString WfService::controlName(qint64 CTRLSIGNALID) const {
    const arp::RTCONTROL *control = m_config.findControl(CTRLSIGNALID);
    return control != nullptr ? control->CTRLSIGNALNAME : QString();
}

}  // namespace client
}  // namespace arp
