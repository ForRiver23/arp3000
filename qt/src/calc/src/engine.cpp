#include "arp/calc/engine.h"

#include "arp/calc/point_source.h"

#include "library_source.h"

#include <QByteArray>
#include <QObject>
#include <QRegularExpression>

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>

#include "lua.hpp"

namespace arp {
namespace calc {

namespace {

/* 每执行这么多条 Lua 指令调用一次计步钩子。 */
const int kHookInterval = 1000;

/* 注册表里的键：取这些静态变量的地址，不会与别的键冲突。 */
char kMissingKey;
char kBlankKey;
char kErrorsKey;
char kRangeMetaKey;
char kLibKey;

/* classify 推到栈上的第一个值：结果的类别。 */
enum ResultKind { ResultNumber = 0, ResultMissing = 1, ResultError = 2, ResultHandle = 3, ResultText = 4 };

Engine *engineOf(lua_State *state)
{
    return *static_cast<Engine **>(lua_getextraspace(state));
}

int readOnlyError(lua_State *state)
{
    lua_rawgetp(state, LUA_REGISTRYINDEX, &kLibKey);
    lua_getfield(state, -1, "__ERR");
    lua_pushliteral(state, "readonly");
    lua_call(state, 1, 1);
    return lua_error(state);
}

/* 给栈上 index 处的表做一个只读代理，推到栈顶。 */
void pushReadOnly(lua_State *state, int index)
{
    index = lua_absindex(state, index);
    lua_newtable(state);
    lua_newtable(state);
    lua_pushvalue(state, index);
    lua_setfield(state, -2, "__index");
    lua_pushcfunction(state, readOnlyError);
    lua_setfield(state, -2, "__newindex");
    lua_pushboolean(state, 0);
    lua_setfield(state, -2, "__metatable");
    lua_setmetatable(state, -2);
}

/* 一个脚本自己的全局表：读不到的去库表里找，写进来的只留在这个表里。 */
void pushEnvironment(lua_State *state)
{
    lua_newtable(state);
    lua_newtable(state);
    lua_rawgetp(state, LUA_REGISTRYINDEX, &kLibKey);
    lua_setfield(state, -2, "__index");
    lua_pushboolean(state, 0);
    lua_setfield(state, -2, "__metatable");
    lua_setmetatable(state, -2);
}

/* 自定义函数（FUNCTABLE）的只读全局表：可读取库表及已登记函数，禁止写入跨周期全局状态。 */
void pushReadOnlyEnvironment(lua_State *state)
{
    lua_newtable(state);
    lua_newtable(state);
    lua_rawgetp(state, LUA_REGISTRYINDEX, &kLibKey);
    lua_setfield(state, -2, "__index");
    lua_pushcfunction(state, readOnlyError);
    lua_setfield(state, -2, "__newindex");
    lua_pushboolean(state, 0);
    lua_setfield(state, -2, "__metatable");
    lua_setmetatable(state, -2);
}

/* 沙箱内的 setmetatable：保留受保护元表拦截，禁止设置 __gc 终结器以防在 GC/析构阶段脱离步数预算执行。 */
int safeSetMetatable(lua_State *state)
{
    const int mtType = lua_type(state, 2);
    luaL_checktype(state, 1, LUA_TTABLE);
    luaL_argexpected(state, mtType == LUA_TNIL || mtType == LUA_TTABLE, 2, "nil or table");
    if (luaL_getmetafield(state, 1, "__metatable") != LUA_TNIL) {
        return luaL_error(state, "cannot change a protected metatable");
    }
    if (mtType == LUA_TTABLE) {
        if (lua_getfield(state, 2, "__gc") != LUA_TNIL) {
            lua_pop(state, 1);
            return luaL_error(state, "__gc metamethod is not allowed");
        }
        lua_pop(state, 1);
    }
    lua_settop(state, 2);
    lua_setmetatable(state, 1);
    return 1;
}

/* 只收文本的 load：load(源码 [, 名字])，返回函数，失败时返回 nil 与原因。拒绝字节码。 */
int safeLoad(lua_State *state)
{
    size_t length = 0;
    const char *source = luaL_checklstring(state, 1, &length);
    const char *name = luaL_optstring(state, 2, "=load");
    if (luaL_loadbufferx(state, source, length, name, "t") != LUA_OK) {
        lua_pushnil(state);
        lua_insert(state, -2);
        return 2;
    }
    pushEnvironment(state);
    lua_setupvalue(state, -2, 1);
    return 1;
}

bool isErrorObject(lua_State *state, int index)
{
    if (lua_type(state, index) != LUA_TTABLE) {
        return false;
    }
    index = lua_absindex(state, index);
    lua_rawgetp(state, LUA_REGISTRYINDEX, &kErrorsKey);
    lua_pushvalue(state, index);
    lua_rawget(state, -2);
    const bool found = lua_toboolean(state, -1) != 0;
    lua_pop(state, 2);
    return found;
}

bool isRegistered(lua_State *state, int index, const void *key)
{
    lua_rawgetp(state, LUA_REGISTRYINDEX, key);
    const bool same = lua_rawequal(state, index, -1) != 0;
    lua_pop(state, 1);
    return same;
}

void setError(QString *error, const QString &message)
{
    if (error != nullptr) {
        *error = message;
    }
}

/* 推出 classify 的四个值：类别、数、代码、参数。 */
void pushOutcome(lua_State *state, int kind, double number, const char *code, const char *arg)
{
    lua_pushinteger(state, kind);
    lua_pushnumber(state, number);
    lua_pushstring(state, code);
    lua_pushstring(state, arg);
}

/* 交给保护模式下的 trampoline 的参数。 */
struct ExecuteCall {
    int handle;
    const QVector<Value> *cells;
    const QVector<QVector<Value> > *ranges;
};

struct CompileCall {
    const QByteArray *source;
    bool tryExpression;
};

struct DefineCall {
    const QByteArray *name;
    const QByteArray *definition;
};

} // namespace

Engine::Engine(const Limits &limits)
    : m_limits(limits)
    , m_state(nullptr)
    , m_points(nullptr)
    , m_memory(0)
    , m_steps(0)
    , m_stepLimitHit(false)
    , m_ready(false)
    , m_allowTextResult(false)
{
    m_state = lua_newstate(&Engine::allocate, this);
    if (m_state == nullptr) {
        m_initError = QObject::tr("计算引擎建不起来：内存上限太小。");
        return;
    }
    *static_cast<Engine **>(lua_getextraspace(m_state)) = this;
    const Value result = runProtected(&Engine::initTrampoline, nullptr);
    if (result.kind == Value::Kind::Error) {
        m_initError = result.message;
        return;
    }
    lua_sethook(m_state, &Engine::countHook, LUA_MASKCOUNT, kHookInterval);
    m_ready = true;
}

Engine::~Engine()
{
    if (m_state != nullptr) {
        lua_close(m_state);
    }
}

bool Engine::isReady() const
{
    return m_ready;
}

QString Engine::initError() const
{
    return m_initError;
}

const Engine::Limits &Engine::limits() const
{
    return m_limits;
}

void Engine::setPointSource(PointSource *source)
{
    m_points = source;
}

void Engine::setAllowTextResult(bool allow)
{
    m_allowTextResult = allow;
}

bool Engine::allowTextResult() const
{
    return m_allowTextResult;
}

qint64 Engine::memoryInUse() const
{
    return m_memory;
}

void *Engine::allocate(void *ud, void *ptr, size_t oldSize, size_t newSize)
{
    Engine *engine = static_cast<Engine *>(ud);
    /* ptr 为空时 oldSize 是对象类型的编号，不是大小。 */
    const qint64 old = ptr == nullptr ? 0 : static_cast<qint64>(oldSize);
    if (newSize == 0) {
        std::free(ptr);
        engine->m_memory -= old;
        return nullptr;
    }
    const size_t kMaxSigned = static_cast<size_t>(std::numeric_limits<qint64>::max());
    if (newSize > kMaxSigned) {
        return nullptr;
    }
    const qint64 requested = static_cast<qint64>(newSize);
    const qint64 grow = requested - old;
    if (grow > 0 && grow > engine->m_limits.maxMemoryBytes - engine->m_memory) {
        return nullptr;
    }
    void *block = std::realloc(ptr, newSize);
    if (block == nullptr) {
        /* Lua 认定缩小不会失败：缩小失败时沿用原来的块。 */
        return grow <= 0 ? ptr : nullptr;
    }
    engine->m_memory += grow;
    return block;
}

void Engine::countHook(lua_State *state, lua_Debug *)
{
    Engine *engine = engineOf(state);
    engine->m_steps += kHookInterval;
    if (engine->m_steps > engine->m_limits.maxSteps) {
        engine->m_stepLimitHit = true;
        luaL_error(state, "step limit");
    }
}

int Engine::pointFunction(lua_State *state)
{
    const PointType type = static_cast<PointType>(lua_tointeger(state, lua_upvalueindex(1)));
    const lua_Number rawId = luaL_checknumber(state, 1);
    const double minId = static_cast<double>(std::numeric_limits<qint64>::min());
    const double maxIdExclusive = 9223372036854775808.0;  // 2^63，防止双精度转 qint64 越界 UB
    if (!std::isfinite(rawId) || rawId < minId || rawId >= maxIdExclusive) {
        lua_rawgetp(state, LUA_REGISTRYINDEX, &kMissingKey);
        lua_pushnil(state);
        return 2;
    }
    const qint64 id = static_cast<qint64>(rawId);
    Engine *engine = engineOf(state);
    PointValue point;
    const bool found = engine->m_points != nullptr && engine->m_points->readPoint(type, id, &point);
    if (found && point.usable && std::isfinite(point.value)) {
        lua_pushnumber(state, point.value);
    } else {
        lua_rawgetp(state, LUA_REGISTRYINDEX, &kMissingKey);
    }
    if (found) {
        lua_pushinteger(state, static_cast<lua_Integer>(point.quality));
    } else {
        lua_pushnil(state);
    }
    return 2;
}

int Engine::initTrampoline(lua_State *state)
{
    luaL_requiref(state, "_G", luaopen_base, 1);
    luaL_requiref(state, LUA_MATHLIBNAME, luaopen_math, 1);
    luaL_requiref(state, LUA_STRLIBNAME, luaopen_string, 1);
    luaL_requiref(state, LUA_TABLIBNAME, luaopen_table, 1);
    lua_settop(state, 0);

    /* string 去掉产生字节码的 dump 和会在 C 里长时间回溯的模式匹配；字符串的元表对脚本隐藏。 */
    lua_getglobal(state, LUA_STRLIBNAME);
    const char *removed[] = {"dump", "find", "match", "gmatch", "gsub"};
    for (size_t i = 0; i < sizeof(removed) / sizeof(removed[0]); ++i) {
        lua_pushnil(state);
        lua_setfield(state, -2, removed[i]);
    }
    lua_pop(state, 1);
    lua_pushliteral(state, "");
    lua_getmetatable(state, -1);
    lua_pushboolean(state, 0);
    lua_setfield(state, -2, "__metatable");
    lua_pop(state, 2);

    lua_newtable(state);
    lua_rawsetp(state, LUA_REGISTRYINDEX, &kMissingKey);
    lua_newtable(state);
    lua_rawsetp(state, LUA_REGISTRYINDEX, &kBlankKey);
    /* 错误对象登记表是弱键表，错误对象没人用了就随垃圾收掉。 */
    lua_newtable(state);
    lua_newtable(state);
    lua_pushliteral(state, "k");
    lua_setfield(state, -2, "__mode");
    lua_setmetatable(state, -2);
    lua_rawsetp(state, LUA_REGISTRYINDEX, &kErrorsKey);
    /* 区域的元表：只用来认出区域，对脚本隐藏。 */
    lua_newtable(state);
    lua_pushboolean(state, 0);
    lua_setfield(state, -2, "__metatable");
    lua_rawsetp(state, LUA_REGISTRYINDEX, &kRangeMetaKey);
    lua_newtable(state);
    lua_rawsetp(state, LUA_REGISTRYINDEX, &kLibKey);

    const char *sources[] = {librarySource(), librarySourcePart2(), librarySourcePart3()};
    const char *chunkNames[] = {"=library", "=library2", "=library3"};
    for (int i = 0; i < 3; ++i) {
        if (luaL_loadbufferx(state, sources[i], std::strlen(sources[i]), chunkNames[i], "t") != LUA_OK) {
            return lua_error(state);
        }
        lua_rawgetp(state, LUA_REGISTRYINDEX, &kLibKey);
        lua_rawgetp(state, LUA_REGISTRYINDEX, &kMissingKey);
        lua_rawgetp(state, LUA_REGISTRYINDEX, &kBlankKey);
        lua_rawgetp(state, LUA_REGISTRYINDEX, &kErrorsKey);
        lua_rawgetp(state, LUA_REGISTRYINDEX, &kRangeMetaKey);
        lua_call(state, 5, 0);
    }

    lua_rawgetp(state, LUA_REGISTRYINDEX, &kLibKey);
    const int lib = lua_gettop(state);
    const char *base[] = {"assert", "error", "ipairs", "next", "pairs", "select", "tonumber", "tostring",
                          "type", "rawequal", "rawlen", "rawget", "getmetatable", "_VERSION"};
    for (size_t i = 0; i < sizeof(base) / sizeof(base[0]); ++i) {
        lua_getglobal(state, base[i]);
        lua_setfield(state, lib, base[i]);
    }
    lua_pushcfunction(state, safeSetMetatable);
    lua_setfield(state, lib, "setmetatable");
    lua_pushcfunction(state, safeLoad);
    lua_setfield(state, lib, "load");
    const char *libraries[] = {LUA_MATHLIBNAME, LUA_STRLIBNAME, LUA_TABLIBNAME};
    for (int i = 0; i < 3; ++i) {
        lua_getglobal(state, libraries[i]);
        pushReadOnly(state, -1);
        lua_setfield(state, lib, libraries[i]);
        lua_pop(state, 1);
    }
    const char *points[] = {"yc", "yx", "ym", "calc"};
    const PointType types[] = {PointType::Analog, PointType::Digital, PointType::Accumulator,
                               PointType::Calculation};
    for (int i = 0; i < 4; ++i) {
        lua_pushinteger(state, static_cast<lua_Integer>(types[i]));
        lua_pushcclosure(state, &Engine::pointFunction, 1);
        lua_setfield(state, lib, points[i]);
    }
    /* 记下内置名字，defineFunction 不许覆盖它们。 */
    Engine *engine = engineOf(state);
    lua_pushnil(state);
    while (lua_next(state, lib) != 0) {
        if (lua_type(state, -2) == LUA_TSTRING) {
            engine->m_builtins.insert(QString::fromUtf8(lua_tostring(state, -2)));
        }
        lua_pop(state, 1);
    }
    lua_settop(state, 0);
    pushOutcome(state, ResultNumber, 0.0, "", "");
    return 4;
}

void Engine::pushValue(lua_State *state, const Value &value)
{
    switch (value.kind) {
    case Value::Kind::Number:
        lua_pushnumber(state, value.number);
        break;
    case Value::Kind::Blank:
        lua_rawgetp(state, LUA_REGISTRYINDEX, &kBlankKey);
        break;
    case Value::Kind::Text: {
        const QByteArray bytes = value.text.toUtf8();
        lua_pushlstring(state, bytes.constData(), static_cast<size_t>(bytes.size()));
        break;
    }
    case Value::Kind::Error: {
        lua_rawgetp(state, LUA_REGISTRYINDEX, &kLibKey);
        lua_getfield(state, -1, "__ERR");
        lua_remove(state, -2);
        lua_pushliteral(state, "message");
        const QByteArray message = value.message.toUtf8();
        lua_pushlstring(state, message.constData(), static_cast<size_t>(message.size()));
        lua_call(state, 2, 1);
        break;
    }
    default:
        lua_rawgetp(state, LUA_REGISTRYINDEX, &kMissingKey);
        break;
    }
}

void Engine::classify(lua_State *state, int index, bool failed)
{
    index = lua_absindex(state, index);
    Engine *engine = engineOf(state);
    if (failed && engine->m_stepLimitHit) {
        pushOutcome(state, ResultError, 0.0, "steps", "");
        return;
    }
    if (isErrorObject(state, index)) {
        lua_getfield(state, index, "code");
        lua_getfield(state, index, "arg");
        const QByteArray code = lua_isstring(state, -2) ? QByteArray(lua_tostring(state, -2)) : QByteArray("user");
        const QByteArray arg = lua_isstring(state, -1) ? QByteArray(lua_tostring(state, -1)) : QByteArray();
        lua_pop(state, 2);
        pushOutcome(state, ResultError, 0.0, code.constData(), arg.constData());
        return;
    }
    if (failed) {
        const char *message = lua_type(state, index) == LUA_TSTRING ? lua_tostring(state, index) : "?";
        pushOutcome(state, ResultError, 0.0, "lua", message);
        return;
    }
    switch (lua_type(state, index)) {
    case LUA_TNUMBER: {
        const double number = lua_tonumber(state, index);
        if (std::isfinite(number)) {
            pushOutcome(state, ResultNumber, number, "", "");
        } else {
            pushOutcome(state, ResultError, 0.0, "nonfinite", "");
        }
        return;
    }
    case LUA_TBOOLEAN:
        pushOutcome(state, ResultNumber, lua_toboolean(state, index) ? 1.0 : 0.0, "", "");
        return;
    case LUA_TSTRING:
        if (engine->m_allowTextResult) {
            size_t len = 0;
            const char *text = lua_tolstring(state, index, &len);
            lua_pushinteger(state, ResultText);
            lua_pushnumber(state, 0.0);
            lua_pushliteral(state, "");
            lua_pushlstring(state, text == nullptr ? "" : text, len);
            return;
        }
        pushOutcome(state, ResultError, 0.0, "type", luaL_typename(state, index));
        return;
    case LUA_TNIL:
    case LUA_TNONE:
        pushOutcome(state, ResultError, 0.0, "noresult", "");
        return;
    default:
        if (isRegistered(state, index, &kMissingKey) || isRegistered(state, index, &kBlankKey)) {
            pushOutcome(state, ResultMissing, 0.0, "", "");
        } else {
            pushOutcome(state, ResultError, 0.0, "type", luaL_typename(state, index));
        }
        return;
    }
}

int Engine::compileTrampoline(lua_State *state)
{
    const CompileCall *call = static_cast<const CompileCall *>(lua_touserdata(state, 1));
    lua_settop(state, 0);
    int status = LUA_ERRSYNTAX;
    if (call->tryExpression) {
        const QByteArray expression = QByteArray("return ") + *call->source;
        status = luaL_loadbufferx(state, expression.constData(), static_cast<size_t>(expression.size()), "=calc",
                                  "t");
        if (status != LUA_OK) {
            lua_pop(state, 1);
        }
    }
    if (status != LUA_OK) {
        status = luaL_loadbufferx(state, call->source->constData(), static_cast<size_t>(call->source->size()),
                                  "=calc", "t");
    }
    if (status != LUA_OK) {
        const char *message = lua_tostring(state, -1);
        pushOutcome(state, ResultError, 0.0, "syntax", message == nullptr ? "" : message);
        return 4;
    }
    pushEnvironment(state);
    lua_setupvalue(state, -2, 1);
    const int handle = luaL_ref(state, LUA_REGISTRYINDEX);
    pushOutcome(state, ResultHandle, static_cast<double>(handle), "", "");
    return 4;
}

int Engine::executeTrampoline(lua_State *state)
{
    const ExecuteCall *call = static_cast<const ExecuteCall *>(lua_touserdata(state, 1));
    lua_settop(state, 0);
    if (lua_rawgeti(state, LUA_REGISTRYINDEX, call->handle) != LUA_TFUNCTION) {
        pushOutcome(state, ResultError, 0.0, "handle", "");
        return 4;
    }
    /* 清空该脚本 _ENV 中上一轮写入的全局变量，防止跨周期执行残留状态，且常规无全局写时零分配。 */
    if (lua_getupvalue(state, -1, 1) != nullptr) {
        if (lua_istable(state, -1)) {
            lua_pushnil(state);
            while (lua_next(state, -2) != 0) {
                lua_pop(state, 1);
                lua_pushvalue(state, -1);
                lua_pushnil(state);
                lua_rawset(state, -4);
            }
        }
        lua_pop(state, 1);
    }
    if (call->cells->isEmpty()) {
        lua_pushnil(state);
    } else {
        lua_createtable(state, call->cells->size(), 0);
        for (int i = 0; i < call->cells->size(); ++i) {
            pushValue(state, call->cells->at(i));
            lua_rawseti(state, -2, i + 1);
        }
    }
    if (call->ranges->isEmpty()) {
        lua_pushnil(state);
    } else {
        lua_createtable(state, call->ranges->size(), 0);
        for (int i = 0; i < call->ranges->size(); ++i) {
            const QVector<Value> &range = call->ranges->at(i);
            lua_createtable(state, range.size(), 0);
            for (int j = 0; j < range.size(); ++j) {
                pushValue(state, range.at(j));
                lua_rawseti(state, -2, j + 1);
            }
            lua_rawgetp(state, LUA_REGISTRYINDEX, &kRangeMetaKey);
            lua_setmetatable(state, -2);
            lua_rawseti(state, -2, i + 1);
        }
    }
    const int status = lua_pcall(state, 2, 1, 0);
    if (status == LUA_ERRMEM) {
        pushOutcome(state, ResultError, 0.0, "memory", "");
        return 4;
    }
    classify(state, -1, status != LUA_OK);
    return 4;
}

int Engine::defineTrampoline(lua_State *state)
{
    const DefineCall *call = static_cast<const DefineCall *>(lua_touserdata(state, 1));
    lua_settop(state, 0);
    const QByteArray source = QByteArray("return ") + *call->definition;
    if (luaL_loadbufferx(state, source.constData(), static_cast<size_t>(source.size()), "=function", "t")
        != LUA_OK) {
        const char *message = lua_tostring(state, -1);
        pushOutcome(state, ResultError, 0.0, "syntax", message == nullptr ? "" : message);
        return 4;
    }
    pushReadOnlyEnvironment(state);
    lua_setupvalue(state, -2, 1);
    const int status = lua_pcall(state, 0, 1, 0);
    if (status != LUA_OK) {
        classify(state, -1, true);
        return 4;
    }
    if (lua_type(state, -1) != LUA_TFUNCTION) {
        pushOutcome(state, ResultError, 0.0, "notfunction", "");
        return 4;
    }
    lua_rawgetp(state, LUA_REGISTRYINDEX, &kLibKey);
    lua_pushvalue(state, -2);
    lua_setfield(state, -2, call->name->constData());
    pushOutcome(state, ResultNumber, 0.0, "", "");
    return 4;
}

Value Engine::runProtected(int (*trampoline)(lua_State *), void *data)
{
    lua_settop(m_state, 0);
    lua_pushcfunction(m_state, trampoline);
    lua_pushlightuserdata(m_state, data);
    m_steps = 0;
    m_stepLimitHit = false;
    const int status = lua_pcall(m_state, 1, 4, 0);
    Value result;
    if (status != LUA_OK) {
        result = Value::makeError(status == LUA_ERRMEM ? errorMessage(QStringLiteral("memory"), QString())
                                                       : errorMessage(QStringLiteral("lua"),
                                                                      QString::fromUtf8(lua_tostring(m_state, -1))));
    } else {
        const int kind = static_cast<int>(lua_tointeger(m_state, -4));
        const double number = lua_tonumber(m_state, -3);
        const QString code = QString::fromUtf8(lua_tostring(m_state, -2));
        size_t argLen = 0;
        const char *argRaw = lua_tolstring(m_state, -1, &argLen);
        const QString arg = QString::fromUtf8(argRaw == nullptr ? "" : argRaw, static_cast<int>(argLen));
        if (kind == ResultError) {
            result = Value::makeError(errorMessage(code, arg));
        } else if (kind == ResultMissing) {
            result = Value::makeMissing();
        } else if (kind == ResultText) {
            result = Value::makeText(arg);
        } else {
            result = Value::makeNumber(number);
        }
    }
    lua_settop(m_state, 0);
    if (result.kind == Value::Kind::Error && (m_stepLimitHit || m_memory > m_limits.maxMemoryBytes / 2)) {
        /* 超限后把这次留下的垃圾收掉，下一次执行从干净的内存开始。 */
        lua_gc(m_state, LUA_GCCOLLECT);
    }
    return result;
}

int Engine::compileChunk(const QByteArray &source, bool tryExpression, QString *error)
{
    if (!m_ready) {
        setError(error, m_initError);
        return 0;
    }
    CompileCall call;
    call.source = &source;
    call.tryExpression = tryExpression;
    const Value result = runProtected(&Engine::compileTrampoline, &call);
    if (result.kind == Value::Kind::Error) {
        setError(error, result.message);
        return 0;
    }
    return static_cast<int>(result.number);
}

int Engine::compileLua(const QString &source, QString *error)
{
    return compileChunk(source.toUtf8(), true, error);
}

int Engine::compileExcel(const QString &formula, ExcelTranslation *translation, QString *error)
{
    const ExcelTranslation translated = ExcelTranslator::translate(formula);
    if (translation != nullptr) {
        *translation = translated;
    }
    if (!translated.ok) {
        setError(error, translated.error);
        return 0;
    }
    return compileChunk(translated.lua.toUtf8(), false, error);
}

Value Engine::execute(int handle, const QVector<Value> &cells, const QVector<QVector<Value> > &ranges)
{
    if (!m_ready) {
        return Value::makeError(m_initError);
    }
    if (handle <= 0) {
        return Value::makeError(errorMessage(QStringLiteral("handle"), QString()));
    }
    ExecuteCall call;
    call.handle = handle;
    call.cells = &cells;
    call.ranges = &ranges;
    return runProtected(&Engine::executeTrampoline, &call);
}

void Engine::release(int handle)
{
    if (m_ready && handle > 0) {
        luaL_unref(m_state, LUA_REGISTRYINDEX, handle);
    }
}

bool Engine::defineFunction(const QString &name, const QString &definition, QString *error)
{
    if (!m_ready) {
        setError(error, m_initError);
        return false;
    }
    static const QRegularExpression identifier(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]*$"));
    if (!identifier.match(name).hasMatch()) {
        setError(error, QObject::tr("函数名「%1」不合法：只能用字母、数字和下划线，不能以数字开头。").arg(name));
        return false;
    }
    if (m_builtins.contains(name)) {
        setError(error, QObject::tr("函数名「%1」与内置函数重名。").arg(name));
        return false;
    }
    const QByteArray nameBytes = name.toUtf8();
    const QByteArray body = definition.toUtf8();
    DefineCall call;
    call.name = &nameBytes;
    call.definition = &body;
    const Value result = runProtected(&Engine::defineTrampoline, &call);
    if (result.kind == Value::Kind::Error) {
        setError(error, result.message);
        return false;
    }
    return true;
}

QString Engine::errorMessage(const QString &code, const QString &arg) const
{
    if (code == QLatin1String("div0")) {
        return QObject::tr("除数为零。");
    }
    if (code == QLatin1String("pow")) {
        return QObject::tr("乘方结果无效。");
    }
    if (code == QLatin1String("argc")) {
        return QObject::tr("%1 的参数个数不对。").arg(arg);
    }
    if (code == QLatin1String("range")) {
        return arg.isEmpty() ? QObject::tr("区域不能参与运算。") : QObject::tr("%1 的参数不能是区域。").arg(arg);
    }
    if (code == QLatin1String("sqrt")) {
        return QObject::tr("SQRT 的参数为负。");
    }
    if (code == QLatin1String("mod0")) {
        return QObject::tr("MOD 的除数为零。");
    }
    if (code == QLatin1String("avg0")) {
        return QObject::tr("AVERAGE 没有可平均的数。");
    }
    if (code == QLatin1String("log")) {
        return QObject::tr("对数参数必须大于零且底数不能为 1。");
    }
    if (code == QLatin1String("trig")) {
        return QObject::tr("反三角函数参数超出 [-1, 1]。");
    }
    if (code == QLatin1String("fact")) {
        return QObject::tr("阶乘或组合数参数无效。");
    }
    if (code == QLatin1String("na")) {
        return QObject::tr("未找到匹配项（#N/A）。");
    }
    if (code == QLatin1String("index")) {
        return QObject::tr("行列索引超出区域范围。");
    }
    if (code == QLatin1String("subtotal")) {
        return QObject::tr("SUBTOTAL 的汇总方式编号不支持。");
    }
    if (code == QLatin1String("ceilfloor")) {
        return QObject::tr("CEILING / FLOOR 参数符号不一致或步长为零。");
    }
    if (code == QLatin1String("unknown")) {
        return QObject::tr("未知函数：%1").arg(arg);
    }
    if (code == QLatin1String("unsupported")) {
        const QStringList alternatives = ExcelTranslator::unsupportedFunctionsWithAlternatives();
        for (int i = 0; i < alternatives.size(); ++i) {
            if (alternatives.at(i).startsWith(arg + QObject::tr("："))) {
                return alternatives.at(i);
            }
        }
        return QObject::tr("%1 不支持。").arg(arg);
    }
    if (code == QLatin1String("badref")) {
        return QObject::tr("无法识别：%1").arg(arg);
    }
    if (code == QLatin1String("num")) {
        return QObject::tr("数字超出范围。");
    }
    if (code == QLatin1String("text")) {
        return QObject::tr("文字不能参与计算。");
    }
    if (code == QLatin1String("compare")) {
        return QObject::tr("缺数不能直接比较大小，请用 GT、LT 等函数。");
    }
    if (code == QLatin1String("readonly")) {
        return QObject::tr("内置的表不能修改。");
    }
    if (code == QLatin1String("steps")) {
        return QObject::tr("超过执行步数上限（%1 步），可能是死循环。").arg(m_limits.maxSteps);
    }
    if (code == QLatin1String("memory")) {
        return QObject::tr("超过内存上限（%1 字节）。").arg(m_limits.maxMemoryBytes);
    }
    if (code == QLatin1String("nonfinite")) {
        return QObject::tr("计算结果不是有限的数。");
    }
    if (code == QLatin1String("noresult")) {
        return QObject::tr("没有给出结果，脚本要用 return 返回一个数。");
    }
    if (code == QLatin1String("type")) {
        return QObject::tr("结果不是数（是 %1）。").arg(arg);
    }
    if (code == QLatin1String("notfunction")) {
        return QObject::tr("定义的不是函数，要写成 function(参数) ... end。");
    }
    if (code == QLatin1String("handle")) {
        return QObject::tr("没有编译成功的脚本。");
    }
    if (code == QLatin1String("syntax")) {
        return QObject::tr("写法有错：%1").arg(arg);
    }
    if (code == QLatin1String("lua")) {
        return QObject::tr("运行出错：%1").arg(arg);
    }
    return arg.isEmpty() ? code : arg;
}

} // namespace calc
} // namespace arp
