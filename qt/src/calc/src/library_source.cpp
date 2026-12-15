#include "library_source.h"

namespace arp {
namespace calc {

namespace {

/*
 * 公共函数库（第一段）：核心运算、统计、逻辑、舍入与基础数学函数。
 * 报表公式（由 Excel 写法翻译而来）和计算量共用这一份。
 * 引擎建好沙箱后依次执行两段，参数依次是：要填的库表 lib、缺数 MISSING、空白 BLANK、
 * 错误对象登记表 errors（弱键表）、区域的元表 RangeMeta（引擎给传进来的区域表都设上它）。
 * 注意：string.find/match/gmatch/gsub 已在加载前从沙箱摘除，两段源码均不使用模式匹配。
 * MSVC 单个字符串字面量不能超过 16 KB，两段均以 static_assert 守住上限。
 */
const char kLibrarySource[] = R"lua(
local lib, MISSING, BLANK, errors, RangeMeta = ...
local floor, ceil, abs, huge, maxOf = math.floor, math.ceil, math.abs, math.huge, math.max
local fmt, sqrt, maxinteger, lower = string.format, math.sqrt, math.maxinteger, string.lower
local sort = table.sort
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
-- RangeMeta 设了 __metatable = false（对脚本隐藏），getmetatable 返回 false，故按哨兵排除法识别区域表。
local function isrange(v) return type(v) == "table" and v ~= MISSING and v ~= BLANK and not iserr(v) end

-- 单个数值：空白、nil 当缺数，真假当 1、0，数字文本当数，区域与其他文字是错误。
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

-- 顶层与 IF 分支的返回值：允许保留文字结果，供报表引擎读取。
local function resultVal(v)
  local t = type(v)
  if t == "number" or t == "string" then return v end
  if v == nil or v == BLANK then return MISSING end
  if t == "boolean" then return v and 1.0 or 0.0 end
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

local function isfiniteNum(r)
  return (r - r) == 0
end

local function finite(r, code)
  if (r - r) ~= 0 then return ERR(code or "num") end
  return r
end

lib.ADD = binary(function(a, b) return finite(a + b, "num") end)
lib.SUB = binary(function(a, b) return finite(a - b, "num") end)
lib.MUL = binary(function(a, b) return finite(a * b, "num") end)
lib.DIV = binary(function(a, b)
  if b == 0 then return ERR("div0") end
  return finite(a / b, "num")
end)
lib.POW = binary(function(a, b) return finite(a ^ b, "pow") end)
lib.NEG = function(a)
  a = scalar(a)
  if isnum(a) then return finite(-a, "num") end
  return a
end
lib.__SCALAR = scalar
lib.__RESULT = resultVal

-- 比较：按量级取相对容差，0.1+0.2 与 0.3 相等；支持文字相等与字典序比较。结果 1 或 0。
local function near(a, b) return abs(a - b) <= maxOf(1, abs(a), abs(b)) * 1e-12 end
local function compareOp(numFn, strFn, mixedResult)
  return function(a, b)
    if isrange(a) or isrange(b) then return ERR("range") end
    if iserr(a) then return a end
    if iserr(b) then return b end
    if a == nil or a == BLANK or a == MISSING then return MISSING end
    if b == nil or b == BLANK or b == MISSING then return MISSING end
    local ta, tb = type(a), type(b)
    if ta == "string" and tb == "string" then
      local na, nb = tonumber(a), tonumber(b)
      if na and nb then return numFn(na, nb) and 1.0 or 0.0 end
      return strFn(lower(a), lower(b)) and 1.0 or 0.0
    end
    if ta == "string" or tb == "string" then
      local sa, sb = scalar(a), scalar(b)
      if isnum(sa) and isnum(sb) then return numFn(sa, sb) and 1.0 or 0.0 end
      if mixedResult ~= nil then return mixedResult end
      return ERR("text")
    end
    a, b = scalar(a), scalar(b)
    local p = problem(a, b)
    if p then return p end
    return numFn(a, b) and 1.0 or 0.0
  end
end
lib.EQ = compareOp(function(a, b) return near(a, b) end, function(a, b) return a == b end, 0.0)
lib.NE = compareOp(function(a, b) return not near(a, b) end, function(a, b) return a ~= b end, 1.0)
lib.LT = compareOp(function(a, b) return a < b and not near(a, b) end, function(a, b) return a < b end, nil)
lib.LE = compareOp(function(a, b) return a < b or near(a, b) end, function(a, b) return a <= b end, nil)
lib.GT = compareOp(function(a, b) return a > b and not near(a, b) end, function(a, b) return a > b end, nil)
lib.GE = compareOp(function(a, b) return a > b or near(a, b) end, function(a, b) return a >= b end, nil)

local function toTextPart(v)
  if isrange(v) then return nil, ERR("range") end
  if iserr(v) then return nil, v end
  if v == nil or v == BLANK or v == MISSING then return nil, MISSING end
  if type(v) == "string" then return v, nil end
  if type(v) == "boolean" then return v and "TRUE" or "FALSE", nil end
  if isnum(v) then return fmt("%.15g", v), nil end
  return nil, ERR("text")
end
lib.CONCAT = function(a, b)
  local sa, ea = toTextPart(a)
  if ea then return ea end
  local sb, eb = toTextPart(b)
  if eb then return eb end
  return sa .. sb
end

-- 统计函数的参数：区域（或普通数组表）里的空白和文字跳过，单值按 scalar。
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
  return finite(t, "num")
end)
lib.AVERAGE = statistic("AVERAGE", function(v, bad)
  if bad then return bad end
  if #v == 0 then return ERR("avg0") end
  local t = 0.0
  for i = 1, #v do t = t + v[i] end
  return finite(t / #v, "num")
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

local function plain(name, low, high, f)
  return function(...)
    local n = select("#", ...)
    if n < low or n > high then return ERR("argc", name) end
    local args = {...}
    for i = 1, n do
      if isrange(args[i]) then return ERR("range", name) end
      args[i] = scalar(args[i])
    end
    return f(n, args)
  end
end

local function firstBad(args, count)
  for i = 1, count do
    if not isnum(args[i]) then return args[i] end
  end
  return nil
end

local function numeric(name, count, f)
  return plain(name, count, count, function(_, a)
    local bad = firstBad(a, count)
    if bad then return bad end
    return f(a[1], a[2])
  end)
end

local function truncDigits(d) return d >= 0 and floor(d) or -floor(-d) end
local function scaledAbs(x, digits)
  if not isfiniteNum(x) or not isfiniteNum(digits) then return nil, nil end
  local factor = 10.0 ^ digits
  if not isfiniteNum(factor) or factor == 0 then return nil, nil end
  local prod = abs(x) * factor
  if not isfiniteNum(prod) then return nil, nil end
  local scaled = tonumber(fmt("%.15g", prod))
  if not scaled or not isfiniteNum(scaled) then return nil, nil end
  return scaled, factor
end
local function excelRound(x, digits)
  if not isfiniteNum(x) or not isfiniteNum(digits) then return ERR("num") end
  local scaled, factor = scaledAbs(x, digits)
  if not scaled then return ERR("num") end
  local r = floor(scaled + 0.5) / factor
  return finite(x < 0 and -r or r, "num")
end

lib.__UNKNOWN = function(name) return ERR("unknown", name) end
lib.__UNSUPPORTED = function(name) return ERR("unsupported", name) end
lib.__BADREF = function(text) return ERR("badref", text) end
lib.__NUM = function() return ERR("num") end
lib.__ERR = ERR
lib.ERROR = function(message) return ERR("user", tostring(message)) end
lib.ISMISSING = function(v) return v == nil or v == MISSING or v == BLANK end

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

lib.__P = {
  ERR = ERR, iserr = iserr, isnum = isnum, isrange = isrange,
  scalar = scalar, resultVal = resultVal, statistic = statistic,
  plain = plain, numeric = numeric, firstBad = firstBad, near = near,
  finite = finite, isfiniteNum = isfiniteNum, truncDigits = truncDigits, scaledAbs = scaledAbs,
  excelRound = excelRound, toTextPart = toTextPart,
}
)lua";

/*
 * 公共函数库（第二段）：统计扩展、逻辑信息、舍入数学、对数三角与组合。
 */
const char kLibrarySourcePart2[] = R"lua(
local lib, MISSING, BLANK, errors, RangeMeta = ...
local P = lib.__P
local ERR, iserr, isnum, isrange = P.ERR, P.iserr, P.isnum, P.isrange
local scalar, resultVal, statistic = P.scalar, P.resultVal, P.statistic
local plain, numeric, firstBad, near = P.plain, P.numeric, P.firstBad, P.near
local finite, isfiniteNum, truncDigits, scaledAbs, excelRound =
  P.finite, P.isfiniteNum, P.truncDigits, P.scaledAbs, P.excelRound

local floor, ceil, abs, sqrt, exp, log, pi =
  math.floor, math.ceil, math.abs, math.sqrt, math.exp, math.log, math.pi
local sin, cos, tan, asin, acos, atan = math.sin, math.cos, math.tan, math.asin, math.acos, math.atan
local maxinteger, fmt, sort = math.maxinteger, string.format, table.sort
local type, select, tonumber = type, select, tonumber

lib.PRODUCT = statistic("PRODUCT", function(v, bad)
  if bad then return bad end
  if #v == 0 then return 0.0 end
  local p = 1.0
  for i = 1, #v do p = p * v[i] end
  return finite(p, "num")
end)
lib.MEDIAN = statistic("MEDIAN", function(v, bad)
  if bad then return bad end
  local cnt = #v
  if cnt == 0 then return ERR("num") end
  sort(v)
  local mid = floor((cnt + 1) / 2)
  if cnt % 2 == 1 then return v[mid] end
  return (v[mid] + v[mid + 1]) / 2.0
end)
local function sampleVar(v, bad)
  if bad then return bad end
  local cnt = #v
  if cnt < 2 then return ERR("div0") end
  local mean = 0.0
  for i = 1, cnt do mean = mean + v[i] end
  mean = mean / cnt
  local acc = 0.0
  for i = 1, cnt do
    local d = v[i] - mean
    acc = acc + d * d
  end
  return acc / (cnt - 1)
end
lib.VAR = statistic("VAR", sampleVar)
lib.STDEV = statistic("STDEV", function(v, bad)
  local vr = sampleVar(v, bad)
  if not isnum(vr) then return vr end
  return sqrt(vr)
end)
lib.COUNTA = function(...)
  local n = select("#", ...)
  if n == 0 then return ERR("argc", "COUNTA") end
  local args = {...}
  local c = 0
  for i = 1, n do
    local a = args[i]
    if type(a) == "table" and a ~= MISSING and a ~= BLANK and not iserr(a) then
      for j = 1, #a do
        local v = a[j]
        if v ~= nil and v ~= BLANK and v ~= MISSING then c = c + 1 end
      end
    elseif a ~= nil and a ~= BLANK and a ~= MISSING then
      c = c + 1
    end
  end
  return c + 0.0
end
lib.COUNTBLANK = function(...)
  local n = select("#", ...)
  if n ~= 1 then return ERR("argc", "COUNTBLANK") end
  local a = ...
  if type(a) == "table" and a ~= MISSING and a ~= BLANK and not iserr(a) then
    local c = 0
    for j = 1, #a do
      local v = a[j]
      if v == nil or v == BLANK or v == MISSING or v == "" then c = c + 1 end
    end
    return c + 0.0
  end
  return (a == nil or a == BLANK or a == MISSING or a == "") and 1.0 or 0.0
end

lib.ISERROR = function(...)
  if select("#", ...) ~= 1 then return ERR("argc", "ISERROR") end
  local v = ...
  if isrange(v) then return ERR("range", "ISERROR") end
  if v == nil or v == BLANK or v == MISSING or iserr(v) then return 1.0 end
  return 0.0
end
lib.ISNUMBER = function(...)
  if select("#", ...) ~= 1 then return ERR("argc", "ISNUMBER") end
  local v = ...
  if isrange(v) then return ERR("range", "ISNUMBER") end
  return type(v) == "number" and 1.0 or 0.0
end
lib.ISBLANK = function(...)
  if select("#", ...) ~= 1 then return ERR("argc", "ISBLANK") end
  local v = ...
  if isrange(v) then return ERR("range", "ISBLANK") end
  return (v == nil or v == BLANK) and 1.0 or 0.0
end
lib.ISTEXT = function(...)
  if select("#", ...) ~= 1 then return ERR("argc", "ISTEXT") end
  local v = ...
  if isrange(v) then return ERR("range", "ISTEXT") end
  return type(v) == "string" and 1.0 or 0.0
end
lib.ERROR_TYPE = function(...)
  if select("#", ...) ~= 1 then return ERR("argc", "ERROR.TYPE") end
  local v = ...
  if isrange(v) then return ERR("range", "ERROR.TYPE") end
  if v == MISSING or v == BLANK or v == nil then return 7.0 end
  if not iserr(v) then return ERR("na") end
  local c = v.code
  if c == "div0" or c == "mod0" or c == "avg0" then return 2.0 end
  if c == "text" or c == "range" or c == "argc" or c == "subtotal" then return 3.0 end
  if c == "index" then return 4.0 end
  if c == "unknown" or c == "unsupported" or c == "badref" then return 5.0 end
  if c == "num" or c == "pow" or c == "sqrt" or c == "log" or c == "trig" or c == "fact" or c == "ceilfloor" then return 6.0 end
  return 7.0
end

lib.IF = function(...)
  local n = select("#", ...)
  if n < 2 or n > 3 then return ERR("argc", "IF") end
  local c, t, f = ...
  if isrange(c) or isrange(t) or (n == 3 and isrange(f)) then return ERR("range", "IF") end
  c = scalar(c)
  if not isnum(c) then return c end
  if c ~= 0 then return resultVal(t) end
  if n == 3 then return resultVal(f) end
  return 0.0
end
lib.TRUE = function(...)
  if select("#", ...) ~= 0 then return ERR("argc", "TRUE") end
  return 1.0
end
lib.FALSE = function(...)
  if select("#", ...) ~= 0 then return ERR("argc", "FALSE") end
  return 0.0
end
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
lib.NOT = numeric("NOT", 1, function(x) if x == 0 then return 1.0 end return 0.0 end)
lib.ABS = numeric("ABS", 1, function(x) return abs(x) + 0.0 end)
lib.SIGN = numeric("SIGN", 1, function(x) if x > 0 then return 1.0 elseif x < 0 then return -1.0 end return 0.0 end)
lib.PI = function(...)
  if select("#", ...) ~= 0 then return ERR("argc", "PI") end
  return pi
end
lib.SQRT = numeric("SQRT", 1, function(x)
  if x < 0 then return ERR("sqrt") end
  return sqrt(x)
end)
lib.POWER = numeric("POWER", 2, function(x, y) return finite(x ^ y, "pow") end)
lib.MOD = numeric("MOD", 2, function(x, y)
  if y == 0 then return ERR("mod0") end
  return finite(x - y * floor(x / y), "num")
end)
lib.ROUND = numeric("ROUND", 2, function(x, d)
  if not isfiniteNum(x) or not isfiniteNum(d) then return ERR("num") end
  return excelRound(x, truncDigits(d))
end)
lib.ROUNDUP = numeric("ROUNDUP", 2, function(x, d)
  if not isfiniteNum(x) or not isfiniteNum(d) then return ERR("num") end
  local scaled, factor = scaledAbs(x, truncDigits(d))
  if not scaled then return ERR("num") end
  local r = ceil(scaled) / factor
  return finite(x < 0 and -r or r, "num")
end)
lib.ROUNDDOWN = numeric("ROUNDDOWN", 2, function(x, d)
  if not isfiniteNum(x) or not isfiniteNum(d) then return ERR("num") end
  local scaled, factor = scaledAbs(x, truncDigits(d))
  if not scaled then return ERR("num") end
  local r = floor(scaled) / factor
  return finite(x < 0 and -r or r, "num")
end)
lib.INT = numeric("INT", 1, function(x) return finite(floor(x) + 0.0, "num") end)
lib.TRUNC = plain("TRUNC", 1, 2, function(n, a)
  local bad = firstBad(a, n)
  if bad then return bad end
  local x = a[1]
  local rawD = n == 2 and a[2] or 0.0
  if not isfiniteNum(x) or not isfiniteNum(rawD) then return ERR("num") end
  local scaled, factor = scaledAbs(x, truncDigits(rawD))
  if not scaled then return ERR("num") end
  local r = floor(scaled) / factor
  return finite(x < 0 and -r or r, "num")
end)
lib.CEILING = numeric("CEILING", 2, function(x, sig)
  if not isfiniteNum(x) or not isfiniteNum(sig) then return ERR("num") end
  if x == 0 then return 0.0 end
  if sig == 0 or (x > 0 and sig < 0) or (x < 0 and sig > 0) then return ERR("ceilfloor") end
  local ratio = x / sig
  if not isfiniteNum(ratio) then return ERR("num") end
  local q = tonumber(fmt("%.15g", ratio))
  if not q or not isfiniteNum(q) then return ERR("num") end
  return finite(ceil(q) * sig, "num")
end)
lib.FLOOR = numeric("FLOOR", 2, function(x, sig)
  if not isfiniteNum(x) or not isfiniteNum(sig) then return ERR("num") end
  if x == 0 then return 0.0 end
  if sig == 0 or (x > 0 and sig < 0) or (x < 0 and sig > 0) then return ERR("ceilfloor") end
  local ratio = x / sig
  if not isfiniteNum(ratio) then return ERR("num") end
  local q = tonumber(fmt("%.15g", ratio))
  if not q or not isfiniteNum(q) then return ERR("num") end
  return finite(floor(q) * sig, "num")
end)
lib.EVEN = numeric("EVEN", 1, function(x)
  if not isfiniteNum(x) then return ERR("num") end
  if x == 0 then return 0.0 end
  local r = ceil(abs(x) / 2.0) * 2.0
  return finite(x < 0 and -r or r, "num")
end)
lib.ODD = numeric("ODD", 1, function(x)
  if not isfiniteNum(x) then return ERR("num") end
  if x == 0 then return 1.0 end
  local k = ceil(abs(x))
  if not isfiniteNum(k) then return ERR("num") end
  if k % 2 == 0 then k = k + 1 end
  return finite(x < 0 and -k or k, "num")
end)

lib.EXP = numeric("EXP", 1, function(x) return finite(exp(x), "num") end)
lib.LN = numeric("LN", 1, function(x)
  if x <= 0 then return ERR("log") end
  return log(x)
end)
lib.LOG10 = numeric("LOG10", 1, function(x)
  if x <= 0 then return ERR("log") end
  return log(x, 10)
end)
lib.LOG = plain("LOG", 1, 2, function(n, a)
  local bad = firstBad(a, n)
  if bad then return bad end
  local x = a[1]
  local base = n == 2 and a[2] or 10.0
  if x <= 0 or base <= 0 or near(base, 1.0) then return ERR("log") end
  return log(x) / log(base)
end)
lib.SIN = numeric("SIN", 1, function(x) return sin(x) end)
lib.COS = numeric("COS", 1, function(x) return cos(x) end)
lib.TAN = numeric("TAN", 1, function(x) return finite(tan(x), "num") end)
lib.ASIN = numeric("ASIN", 1, function(x)
  if x < -1 or x > 1 then return ERR("trig") end
  return asin(x)
end)
lib.ACOS = numeric("ACOS", 1, function(x)
  if x < -1 or x > 1 then return ERR("trig") end
  return acos(x)
end)
lib.ATAN = numeric("ATAN", 1, function(x) return atan(x) end)
lib.ATAN2 = numeric("ATAN2", 2, function(x, y)
  if x == 0 and y == 0 then return ERR("div0") end
  return atan(y, x)
end)
lib.RADIANS = numeric("RADIANS", 1, function(d) return d * pi / 180.0 end)
lib.DEGREES = numeric("DEGREES", 1, function(r) return r * 180.0 / pi end)
lib.FACT = numeric("FACT", 1, function(n)
  local k = floor(n)
  if k < 0 or k > 170 then return ERR("fact") end
  local r = 1.0
  for i = 2, k do r = r * i end
  return r
end)
lib.COMBIN = numeric("COMBIN", 2, function(n, k)
  local ni, ki = floor(n), floor(k)
  if ni < 0 or ki < 0 or ki > ni then return ERR("fact") end
  if ki > ni - ki then ki = ni - ki end
  local r = 1.0
  for i = 1, ki do r = r * (ni - ki + i) / i end
  return finite(r, "fact")
end)
)lua";

/*
 * 公共函数库（第三段）：条件汇总、查表引用与 UTF-8 文本函数。
 * 执行完末尾移除临时桥梁 lib.__P，不向脚本暴露内部表。
 */
const char kLibrarySourcePart3[] = R"lua(
local lib, MISSING, BLANK, errors, RangeMeta = ...
local P = lib.__P
local ERR, iserr, isnum, isrange = P.ERR, P.iserr, P.isnum, P.isrange
local scalar, resultVal, near, excelRound, toTextPart =
  P.scalar, P.resultVal, P.near, P.excelRound, P.toTextPart

local floor, abs = math.floor, math.abs
local sub, byte, lower, fmt, concat = string.sub, string.byte, string.lower, string.format, table.concat
local type, select, tonumber = type, select, tonumber

-- 条件匹配器（COUNTIF / SUMIF），不用模式匹配
local function parseCriteria(crit)
  if isnum(crit) then return "=", crit, nil end
  if type(crit) == "boolean" then return "=", crit and 1.0 or 0.0, nil end
  if type(crit) ~= "string" then return nil, nil, nil end
  local op, rest = "=", crit
  local p2 = sub(crit, 1, 2)
  local p1 = sub(crit, 1, 1)
  if p2 == ">=" or p2 == "<=" or p2 == "<>" then
    op, rest = p2, sub(crit, 3)
  elseif p1 == ">" or p1 == "<" or p1 == "=" then
    op, rest = p1, sub(crit, 2)
  end
  local num = tonumber(rest)
  if num then return op, num, nil end
  return op, nil, lower(rest)
end

local function matchCriteria(v, op, numTarget, strTarget)
  if v == nil or v == BLANK or v == MISSING or iserr(v) then return false end
  if numTarget ~= nil then
    local x = isnum(v) and v or (type(v) == "string" and tonumber(v) or nil)
    if not x then return false end
    if op == "=" then return near(x, numTarget) end
    if op == "<>" then return not near(x, numTarget) end
    if op == ">" then return x > numTarget and not near(x, numTarget) end
    if op == ">=" then return x > numTarget or near(x, numTarget) end
    if op == "<" then return x < numTarget and not near(x, numTarget) end
    if op == "<=" then return x < numTarget or near(x, numTarget) end
    return false
  end
  if strTarget ~= nil then
    local s = lower(type(v) == "string" and v or (isnum(v) and fmt("%.15g", v) or ""))
    if op == "=" then return s == strTarget end
    if op == "<>" then return s ~= strTarget end
    if op == ">" then return s > strTarget end
    if op == ">=" then return s >= strTarget end
    if op == "<" then return s < strTarget end
    if op == "<=" then return s <= strTarget end
  end
  return false
end

local function asList(a)
  if type(a) == "table" and a ~= MISSING and a ~= BLANK and not iserr(a) then return a end
  return {a}
end

lib.COUNTIF = function(...)
  if select("#", ...) ~= 2 then return ERR("argc", "COUNTIF") end
  local rng, crit = ...
  if isrange(crit) then return ERR("range", "COUNTIF") end
  if iserr(crit) then return crit end
  local op, numT, strT = parseCriteria(crit)
  if not op then return 0.0 end
  local list = asList(rng)
  local c = 0
  for i = 1, #list do
    if matchCriteria(list[i], op, numT, strT) then c = c + 1 end
  end
  return c + 0.0
end

lib.SUMIF = function(...)
  local n = select("#", ...)
  if n < 2 or n > 3 then return ERR("argc", "SUMIF") end
  local rng, crit, sumRng = ...
  if isrange(crit) then return ERR("range", "SUMIF") end
  if iserr(crit) then return crit end
  local op, numT, strT = parseCriteria(crit)
  if not op then return 0.0 end
  local list = asList(rng)
  local sums = n == 3 and asList(sumRng) or list
  local total = 0.0
  for i = 1, #list do
    if matchCriteria(list[i], op, numT, strT) then
      local sv = sums[i]
      if isnum(sv) then total = total + sv end
    end
  end
  return total
end

lib.SUMPRODUCT = function(...)
  local n = select("#", ...)
  if n == 0 then return ERR("argc", "SUMPRODUCT") end
  local args = {...}
  local lists, len = {}, nil
  for i = 1, n do
    local l = asList(args[i])
    if len == nil then len = #l elseif #l ~= len then return ERR("range", "SUMPRODUCT") end
    lists[i] = l
  end
  local total = 0.0
  for idx = 1, len do
    local prod = 1.0
    for i = 1, n do
      local v = lists[i][idx]
      if iserr(v) then return v end
      if v == MISSING then return MISSING end
      if isnum(v) then prod = prod * v else prod = 0.0 end
    end
    total = total + prod
  end
  return total
end

local subtotalMap = {
  [1] = lib.AVERAGE, [2] = lib.COUNT, [3] = lib.COUNTA, [4] = lib.MAX,
  [5] = lib.MIN, [6] = lib.PRODUCT, [7] = lib.STDEV, [9] = lib.SUM, [10] = lib.VAR,
}
lib.SUBTOTAL = function(...)
  local n = select("#", ...)
  if n < 2 then return ERR("argc", "SUBTOTAL") end
  local code = ...
  if isrange(code) then return ERR("range", "SUBTOTAL") end
  code = scalar(code)
  if not isnum(code) then return code end
  local id = floor(code)
  if id > 100 then id = id - 100 end
  local fn = subtotalMap[id]
  if not fn then return ERR("subtotal") end
  return fn(select(2, ...))
end

-- 查找与引用
local function equalLookup(a, b)
  if isnum(a) and isnum(b) then return near(a, b) end
  if type(a) == "string" and type(b) == "string" then return lower(a) == lower(b) end
  return false
end
local function lessEqLookup(a, b)
  if isnum(a) and isnum(b) then return a < b or near(a, b) end
  if type(a) == "string" and type(b) == "string" then return lower(a) <= lower(b) end
  return false
end
local function greaterEqLookup(a, b)
  if isnum(a) and isnum(b) then return a > b or near(a, b) end
  if type(a) == "string" and type(b) == "string" then return lower(a) >= lower(b) end
  return false
end

lib.VLOOKUP = function(...)
  local n = select("#", ...)
  if n < 3 or n > 4 then return ERR("argc", "VLOOKUP") end
  local key, tbl, colIdx, approx = ...
  if isrange(key) or isrange(colIdx) or (n == 4 and isrange(approx)) then return ERR("range", "VLOOKUP") end
  if iserr(key) then return key end
  if key == nil or key == BLANK or key == MISSING then return MISSING end
  if not isrange(tbl) then return ERR("range", "VLOOKUP") end
  colIdx = scalar(colIdx)
  if not isnum(colIdx) then return colIdx end
  local ci = floor(colIdx)
  local rows, cols = tbl.rows or #tbl, tbl.cols or 1
  if ci < 1 or ci > cols then return ERR("index") end
  local exact = false
  if n == 4 then
    local ap = scalar(approx)
    if not isnum(ap) then return ap end
    exact = (ap == 0)
  end
  if exact then
    for r = 1, rows do
      if equalLookup(tbl[(r - 1) * cols + 1], key) then
        return resultVal(tbl[(r - 1) * cols + ci])
      end
    end
    return ERR("na")
  end
  local best = nil
  for r = 1, rows do
    local cell = tbl[(r - 1) * cols + 1]
    if lessEqLookup(cell, key) then best = r end
  end
  if not best then return ERR("na") end
  return resultVal(tbl[(best - 1) * cols + ci])
end

lib.INDEX = function(...)
  local n = select("#", ...)
  if n < 2 or n > 3 then return ERR("argc", "INDEX") end
  local tbl, rowNum, colNum = ...
  if not isrange(tbl) then return ERR("range", "INDEX") end
  if isrange(rowNum) or (n == 3 and isrange(colNum)) then return ERR("range", "INDEX") end
  rowNum = scalar(rowNum)
  if not isnum(rowNum) then return rowNum end
  local rows, cols = tbl.rows or #tbl, tbl.cols or 1
  local r = floor(rowNum)
  if n == 2 then
    if rows == 1 then
      if r < 1 or r > cols then return ERR("index") end
      return resultVal(tbl[r])
    end
    if cols == 1 then
      if r < 1 or r > rows then return ERR("index") end
      return resultVal(tbl[r])
    end
    return ERR("index")
  end
  colNum = scalar(colNum)
  if not isnum(colNum) then return colNum end
  local c = floor(colNum)
  if r < 1 or r > rows or c < 1 or c > cols then return ERR("index") end
  return resultVal(tbl[(r - 1) * cols + c])
end

lib.MATCH = function(...)
  local n = select("#", ...)
  if n < 2 or n > 3 then return ERR("argc", "MATCH") end
  local key, rng, mode = ...
  if isrange(key) or (n == 3 and isrange(mode)) then return ERR("range", "MATCH") end
  if iserr(key) then return key end
  if key == nil or key == BLANK or key == MISSING then return MISSING end
  if not isrange(rng) then return ERR("range", "MATCH") end
  local m = 1
  if n == 3 then
    mode = scalar(mode)
    if not isnum(mode) then return mode end
    m = mode == 0 and 0 or (mode > 0 and 1 or -1)
  end
  if m == 0 then
    for i = 1, #rng do
      if equalLookup(rng[i], key) then return i + 0.0 end
    end
    return ERR("na")
  end
  local best = nil
  for i = 1, #rng do
    if m > 0 then
      if lessEqLookup(rng[i], key) then best = i end
    else
      if greaterEqLookup(rng[i], key) then best = i end
    end
  end
  if not best then return ERR("na") end
  return best + 0.0
end

lib.ROWS = function(...)
  if select("#", ...) ~= 1 then return ERR("argc", "ROWS") end
  local a = ...
  if isrange(a) then return (a.rows or #a) + 0.0 end
  if iserr(a) then return a end
  return 1.0
end
lib.COLUMNS = function(...)
  if select("#", ...) ~= 1 then return ERR("argc", "COLUMNS") end
  local a = ...
  if isrange(a) then return (a.cols or 1) + 0.0 end
  if iserr(a) then return a end
  return 1.0
end

-- UTF-8 字符拆解（无模式匹配）
local function utf8Chars(s)
  local chars, idx, len = {}, 1, #s
  while idx <= len do
    local b = byte(s, idx)
    local step = b < 0x80 and 1 or (b < 0xE0 and 2 or (b < 0xF0 and 3 or 4))
    chars[#chars + 1] = sub(s, idx, idx + step - 1)
    idx = idx + step
  end
  return chars
end

local function addCommas(intPart)
  local len = #intPart
  if len <= 3 then return intPart end
  local out, rem = {}, len % 3
  if rem > 0 then out[#out + 1] = sub(intPart, 1, rem) end
  for i = rem + 1, len, 3 do
    out[#out + 1] = sub(intPart, i, i + 2)
  end
  return concat(out, ",")
end

lib.TEXT = function(...)
  if select("#", ...) ~= 2 then return ERR("argc", "TEXT") end
  local val, pattern = ...
  if isrange(val) or isrange(pattern) then return ERR("range", "TEXT") end
  if iserr(val) then return val end
  if iserr(pattern) then return pattern end
  val = scalar(val)
  if not isnum(val) then return val end
  if type(pattern) ~= "string" then return ERR("text") end
  local isPct = #pattern > 0 and sub(pattern, #pattern, #pattern) == "%"
  local core = isPct and sub(pattern, 1, #pattern - 1) or pattern
  local num = isPct and (val * 100.0) or val
  local hasComma, dotPos = false, nil
  for i = 1, #core do
    local ch = sub(core, i, i)
    if ch == "," then hasComma = true
    elseif ch == "." and not dotPos then dotPos = i end
  end
  local decimals = 0
  if dotPos then
    for i = dotPos + 1, #core do
      local ch = sub(core, i, i)
      if ch == "0" or ch == "#" then decimals = decimals + 1 end
    end
  end
  local rounded = excelRound(num, decimals)
  if not isnum(rounded) then return rounded end
  if abs(rounded) < 1e-12 then rounded = 0.0 end
  local s = fmt("%." .. decimals .. "f", rounded)
  if hasComma then
    local neg = sub(s, 1, 1) == "-"
    local body = neg and sub(s, 2) or s
    local dpos = nil
    for i = 1, #body do if sub(body, i, i) == "." then dpos = i break end end
    local ip = dpos and sub(body, 1, dpos - 1) or body
    local fp = dpos and sub(body, dpos) or ""
    s = (neg and "-" or "") .. addCommas(ip) .. fp
  end
  return isPct and (s .. "%") or s
end

lib.LEN = function(...)
  if select("#", ...) ~= 1 then return ERR("argc", "LEN") end
  local s, e = toTextPart(...)
  if e then return e end
  return #utf8Chars(s) + 0.0
end
lib.LEFT = function(...)
  local n = select("#", ...)
  if n < 1 or n > 2 then return ERR("argc", "LEFT") end
  local raw, cnt = ...
  local s, e = toTextPart(raw)
  if e then return e end
  local k = 1
  if n == 2 then
    if isrange(cnt) then return ERR("range", "LEFT") end
    cnt = scalar(cnt)
    if not isnum(cnt) then return cnt end
    k = floor(cnt)
    if k < 0 then return ERR("num") end
  end
  local chars = utf8Chars(s)
  local out = {}
  for i = 1, k do if chars[i] then out[i] = chars[i] end end
  return concat(out)
end
lib.RIGHT = function(...)
  local n = select("#", ...)
  if n < 1 or n > 2 then return ERR("argc", "RIGHT") end
  local raw, cnt = ...
  local s, e = toTextPart(raw)
  if e then return e end
  local k = 1
  if n == 2 then
    if isrange(cnt) then return ERR("range", "RIGHT") end
    cnt = scalar(cnt)
    if not isnum(cnt) then return cnt end
    k = floor(cnt)
    if k < 0 then return ERR("num") end
  end
  local chars = utf8Chars(s)
  local total = #chars
  local start = total - k + 1
  if start < 1 then start = 1 end
  local out = {}
  for i = start, total do out[#out + 1] = chars[i] end
  return concat(out)
end
lib.MID = function(...)
  if select("#", ...) ~= 3 then return ERR("argc", "MID") end
  local raw, st, cnt = ...
  local s, e = toTextPart(raw)
  if e then return e end
  if isrange(st) or isrange(cnt) then return ERR("range", "MID") end
  st, cnt = scalar(st), scalar(cnt)
  if not isnum(st) then return st end
  if not isnum(cnt) then return cnt end
  local si, ki = floor(st), floor(cnt)
  if si < 1 or ki < 0 then return ERR("num") end
  local chars = utf8Chars(s)
  local out = {}
  for i = si, si + ki - 1 do if chars[i] then out[#out + 1] = chars[i] end end
  return concat(out)
end
lib.CONCATENATE = function(...)
  local n = select("#", ...)
  if n == 0 then return ERR("argc", "CONCATENATE") end
  local args, out = {...}, {}
  for i = 1, n do
    local s, e = toTextPart(args[i])
    if e then return e end
    out[i] = s
  end
  return concat(out)
end
lib.TRIM = function(...)
  if select("#", ...) ~= 1 then return ERR("argc", "TRIM") end
  local s, e = toTextPart(...)
  if e then return e end
  local out, inSpace = {}, true
  for i = 1, #s do
    local ch = sub(s, i, i)
    if ch == " " then
      if not inSpace then out[#out + 1] = " " inSpace = true end
    else
      out[#out + 1] = ch
      inSpace = false
    end
  end
  if #out > 0 and out[#out] == " " then out[#out] = nil end
  return concat(out)
end

lib.__P = nil
)lua";

static_assert(sizeof(kLibrarySource) < 16000, "MSVC 单个字符串字面量不能超过 16 KB");
static_assert(sizeof(kLibrarySourcePart2) < 16000, "MSVC 单个字符串字面量不能超过 16 KB");
static_assert(sizeof(kLibrarySourcePart3) < 16000, "MSVC 单个字符串字面量不能超过 16 KB");

} // namespace

const char *librarySource()
{
    return kLibrarySource;
}

const char *librarySourcePart2()
{
    return kLibrarySourcePart2;
}

const char *librarySourcePart3()
{
    return kLibrarySourcePart3;
}

} // namespace calc
} // namespace arp
