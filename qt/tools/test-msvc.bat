@echo off
rem 在构建目录里跑 ctest --output-on-failure，并返回 ctest 的退出码。
rem 用法：qt\tools\test-msvc.bat [构建目录] [ctest 参数 ...]
rem 构建目录缺省是 qt\build-msvc。第一个参数以 - 开头时视为 ctest 参数，构建目录用缺省值。
rem 例：qt\tools\test-msvc.bat -R protocol -V
rem 测试前要先用 build-msvc.bat 构建整树。需要 ARP_QT_DIR（Qt 5 msvc2019_64 前缀），值只在本机 shell 里给。
setlocal
if "%ARP_QT_DIR%"=="" ( echo ARP_QT_DIR is not set & exit /b 2 )

set "SRC=%~dp0.."
set "B=%SRC%\build-msvc"
set "F=%~1"
if "%F%"=="" (
    shift
) else if "%F:~0,1%"=="-" (
    rem 第一个参数是 ctest 参数，构建目录用缺省值
) else (
    set "B=%~1"
    shift
)

if not exist "%B%\CTestTestfile.cmake" (
    echo %B% 下没有 CTestTestfile.cmake。先运行 qt\tools\build-msvc.bat，并确认 ARP_BUILD_TESTS=ON。
    exit /b 2
)

rem 收集其余参数。%1..%9 只够九个，这里用循环全部透传。
set "CT="
:collect
if "%~1"=="" goto run
set "CT=%CT% %1"
shift
goto collect

:run
set "PATH=%ARP_QT_DIR%\bin;%B%\bin;%PATH%"
set "QT_PLUGIN_PATH=%ARP_QT_DIR%\plugins"
set "QT_QPA_PLATFORM=offscreen"
pushd "%B%"
ctest --output-on-failure %CT%
set "RC=%errorlevel%"
popd
exit /b %RC%
