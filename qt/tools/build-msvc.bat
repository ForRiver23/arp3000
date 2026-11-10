@echo off
rem 在 Windows 上用 MSVC + Ninja 配置并构建整个 qt 树。
rem 用法：qt\tools\build-msvc.bat [构建目录] [ninja 目标 ...]
rem 构建目录缺省是 qt\build-msvc（已被 .gitignore 的 qt/build-*/ 忽略）。
rem 需要两个环境变量，值只在本机 shell 里给，不要写进仓库：
rem   ARP_QT_DIR  Qt 5 msvc2019_64 前缀（其下有 lib\cmake\Qt5）
rem   ARP_VCVARS  Visual Studio 的 vcvars64.bat 完整路径
setlocal
if "%ARP_QT_DIR%"=="" ( echo ARP_QT_DIR is not set & exit /b 2 )
if "%ARP_VCVARS%"=="" ( echo ARP_VCVARS is not set & exit /b 2 )
call "%ARP_VCVARS%" >nul 2>nul
set "PATH=%ARP_QT_DIR%\bin;%PATH%"
set "SRC=%~dp0.."
set "B=%~1"
if "%B%"=="" set "B=%SRC%\build-msvc"
shift
cmake -S "%SRC%" -B "%B%" -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=%ARP_QT_DIR%"
if errorlevel 1 exit /b 1
cmake --build "%B%" -- -k 0 %1 %2 %3 %4 %5 %6 %7 %8 %9
