#include "library_source.h"

namespace arp {
namespace calc {

namespace {

/*
 * 公共函数库，报表公式（由 Excel 写法翻译而来）和计算量共用这一份。
 * 引擎建好沙箱后执行一次，参数依次是：要填的库表 lib、缺数 MISSING、空白 BLANK、
 * 错误对象登记表 errors（弱键表）、区域的元表 RangeMeta（引擎给传进来的区域表都设上它）。
 * 错误对象只带代码 code 和参数 arg，原因的文字由 C++ 一侧按代码给出（可翻译）。
 * 只用到本段开头取成局部变量的标准函数，沙箱里的用户代码改不到它们。
 * MSVC 单个字符串字面量不能超过 16 KB，本段要保持在这个大小以内（见文件末尾的 static_assert）。
 */
const char kLibrarySource[] = R"lua(
local lib, MISSING, BLANK, errors, RangeMeta = ...
local floor, abs, huge, maxOf = math.floor, math.abs, math.huge, math.max
local fmt, sqrt, maxinteger = string.format, math.sqrt, math.maxinteger
local type, select, tonumber, tostring, setmetatable, getmetatable, error, pairs =
  type, select, tonumber, tostring, setmetatable, getmetatable, error, pairs

local ErrorMeta = {}
local function ERR(code, arg)
  local e = setmetatable({code = code, arg = arg}, ErrorMeta)
  errors[e] = true
  return e
end
local function iserr(v) return type(v) == "table" and errors[v] == true end
local function isnum(v) return type(v) == "number" end

-- 单个值：空白、nil 当缺数，真假当 1、0，数字文本当数，区域与其他文字是错误。
local function scalar(v)
  local t = type(v)
  if t == "number" then return v end
  if v == nil or v == BLANK then return MISSING end
  if t == "boolean" then return v and 1.0 or 0.0 end
  if t == "string" then
    local n = tonumber(v)
    if n then return n end
    return ERR("text")
  end
  if t == "table" and (v == MISSING or iserr(v)) then return v end
  if t == "table" then return ERR("range") end
  return ERR("text")
end

-- 两个单值里先出问题的那个：错误优先于缺数；都是数时返回 nil。
local function problem(a, b)
  if iserr(a) then return a end
  if iserr(b) then return b end
  if not isnum(a) then return a end
  if not isnum(b) then return b end
  return nil
end

local function binary(f)
  return function(a, b)
    a, b = scalar(a), scalar(b)
    local p = problem(a, b)
    if p then return p end
    return f(a, b)
  end
end

local function finite(r)
  if r ~= r or r == huge or r == -huge then return ERR("pow") end
  return r
end

lib.ADD = binary(function(a, b) return a + b end)
lib.SUB = binary(function(a, b) return a - b end)
lib.MUL = binary(function(a, b) return a * b end)
lib.DIV = binary(function(a, b)
  if b == 0 then return ERR("div0") end
  return a / b
end)
lib.POW = binary(function(a, b) return finite(a ^ b) end)
lib.NEG = function(a)
  a = scalar(a)
  if isnum(a) then return -a end
  return a
end
lib.__SCALAR = scalar

-- 比较：按量级取相对容差，0.1+0.2 与 0.3 相等。结果 1 或 0。
local function near(a, b) return abs(a - b) <= maxOf(1, abs(a), abs(b)) * 1e-12 end
local function truth(f) return binary(function(a, b) return f(a, b) and 1.0 or 0.0 end) end
lib.EQ = truth(function(a, b) return near(a, b) end)
lib.NE = truth(function(a, b) return not near(a, b) end)
lib.LT = truth(function(a, b) return a < b and not near(a, b) end)
lib.LE = truth(function(a, b) return a < b or near(a, b) end)
lib.GT = truth(function(a, b) return a > b and not near(a, b) end)
lib.GE = truth(function(a, b) return a > b or near(a, b) end)

-- 统计函数的参数：区域（或普通数组表）里的空白和文字跳过，单值按 scalar。
-- 返回数的列表和第一个问题值（错误优先于缺数）。
local function collect(...)
  local n = select("#", ...)
  local args = {...}
  local values, count, bad = {}, 0, nil
  for i = 1, n do
    local a = args[i]
    if type(a) == "table" and a ~= MISSING and a ~= BLANK and not iserr(a) then
      for j = 1, #a do
        local v = a[j]
        if isnum(v) then
          count = count + 1
          values[count] = v
        elseif (v == MISSING or iserr(v)) and (bad == nil or (iserr(v) and not iserr(bad))) then
          bad = v
        end
      end
    else
      local v = scalar(a)
      if isnum(v) then
        count = count + 1
        values[count] = v
      elseif bad == nil or (iserr(v) and not iserr(bad)) then
        bad = v
      end
    end
  end
  return values, bad, n
end

local function statistic(name, finish)
  return function(...)
    local values, bad, n = collect(...)
    if n == 0 then return ERR("argc", name) end
    return finish(values, bad)
  end
end

lib.SUM = statistic("SUM", function(v, bad)
  if bad then return bad end
  local t = 0.0
  for i = 1, #v do t = t + v[i] end
  return t
end)
lib.AVERAGE = statistic("AVERAGE", function(v, bad)
  if bad then return bad end
  if #v == 0 then return ERR("avg0") end
  local t = 0.0
  for i = 1, #v do t = t + v[i] end
  return t / #v
end)
lib.AVG = lib.AVERAGE
lib.MAX = statistic("MAX", function(v, bad)
  if bad then return bad end
  local best = v[1] or 0.0
  for i = 2, #v do if v[i] > best then best = v[i] end end
  return best
end)
lib.MIN = statistic("MIN", function(v, bad)
  if bad then return bad end
  local best = v[1] or 0.0
  for i = 2, #v do if v[i] < best then best = v[i] end end
  return best
end)
lib.COUNT = statistic("COUNT", function(v) return #v + 0.0 end)

-- 其余函数的参数都是单值：区域报错，再按 scalar 换算。参数个数不对报错。
local function plain(name, low, high, f)
  return function(...)
    local n = select("#", ...)
    if n < low or n > high then return ERR("argc", name) end
    local args = {...}
    for i = 1, n do
      if type(args[i]) == "table" and getmetatable(args[i]) == RangeMeta then return ERR("range", name) end
      args[i] = scalar(args[i])
    end
    return f(n, args)
  end
end

-- 前 count 个参数里第一个不是数的（错误、缺数），都是数时返回 nil。
local function firstBad(args, count)
  for i = 1, count do
    if not isnum(args[i]) then return args[i] end
  end
  return nil
end

lib.ISERROR = plain("ISERROR", 1, 1, function(_, a)
  if isnum(a[1]) then return 0.0 end
  return 1.0
end)
lib.IF = plain("IF", 2, 3, function(n, a)
  if not isnum(a[1]) then return a[1] end
  if a[1] ~= 0 then return a[2] end
  if n == 3 then return a[3] end
  return 0.0
end)
local function logic(name, all)
  return plain(name, 1, maxinteger, function(n, a)
    local result = all
    for i = 1, n do
      if not isnum(a[i]) then return a[i] end
      if all then result = result and a[i] ~= 0 else result = result or a[i] ~= 0 end
    end
    return result and 1.0 or 0.0
  end)
end
lib.AND = logic("AND", true)
lib.OR = logic("OR", false)
local function numeric(name, count, f)
  return plain(name, count, count, function(_, a)
    local bad = firstBad(a, count)
    if bad then return bad end
    return f(a[1], a[2])
  end)
end
lib.NOT = numeric("NOT", 1, function(x) if x == 0 then return 1.0 end return 0.0 end)
lib.ABS = numeric("ABS", 1, function(x) return abs(x) + 0.0 end)
lib.SQRT = numeric("SQRT", 1, function(x)
  if x < 0 then return ERR("sqrt") end
  return sqrt(x)
end)
lib.POWER = numeric("POWER", 2, function(x, y) return finite(x ^ y) end)
lib.MOD = numeric("MOD", 2, function(x, y)
  if y == 0 then return ERR("mod0") end
  return x - y * floor(x / y)
end)

-- Excel 的 ROUND：半数远离零。先按 15 位有效数字规整，2.675 保留两位得 2.68。
local function excelRound(x, digits)
  if x ~= x or x == huge or x == -huge then return x end
  local factor = 10.0 ^ digits
  local scaled = tonumber(fmt("%.15g", abs(x) * factor))
  local r = floor(scaled + 0.5) / factor
  if x < 0 then return -r end
  return r
end
lib.ROUND = numeric("ROUND", 2, function(x, d)
  local digits = d >= 0 and floor(d) or -floor(-d)
  return excelRound(x, digits)
end)

-- 翻译器用到的辅助函数：未知函数、不支持的函数、认不出的引用、超出范围的数。
lib.__UNKNOWN = function(name) return ERR("unknown", name) end
lib.__UNSUPPORTED = function(name) return ERR("unsupported", name) end
lib.__BADREF = function(text) return ERR("badref", text) end
lib.__NUM = function() return ERR("num") end
-- 引擎从 C++ 传进错误值时用它造错误对象。
lib.__ERR = ERR
-- 脚本里主动给出错误：ERROR("原因")。
lib.ERROR = function(message) return ERR("user", tostring(message)) end
lib.ISMISSING = function(v) return v == nil or v == MISSING or v == BLANK end

-- 缺数、空白和错误对象参与 Lua 运算时照样传播：结果是先出问题的那个值。
-- 比较大小不能返回缺数（Lua 只认真假），所以报错，脚本里请用 GT、LT 等函数。
local function sentinelArith(a, b)
  a, b = scalar(a), scalar(b)
  return problem(a, b) or MISSING
end
local function compareError() error(ERR("compare"), 0) end
local sentinelMeta = {
  __add = sentinelArith, __sub = sentinelArith, __mul = sentinelArith, __div = sentinelArith,
  __mod = sentinelArith, __pow = sentinelArith, __idiv = sentinelArith, __concat = sentinelArith,
  __unm = function(a) return scalar(a) end,
  __lt = compareError, __le = compareError,
  __tostring = function() return "*" end,
  __metatable = false,
}
setmetatable(MISSING, sentinelMeta)
setmetatable(BLANK, sentinelMeta)
for k, v in pairs(sentinelMeta) do ErrorMeta[k] = v end
ErrorMeta.__tostring = function(e) return "#" .. tostring(e.code) end
lib.MISSING = MISSING
)lua";

static_assert(sizeof(kLibrarySource) < 16000, "MSVC 单个字符串字面量不能超过 16 KB");

} // namespace

const char *librarySource()
{
    return kLibrarySource;
}

} // namespace calc
} // namespace arp
