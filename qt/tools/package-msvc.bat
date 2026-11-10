@echo off
rem 构建整树，cmake --install 到暂存目录，再用暂存目录自己的 bin 运行 arp_studio_main --check（offscreen）。
rem 用法：qt\tools\package-msvc.bat [暂存目录] [构建目录]
rem 缺省暂存目录 qt\build-msvc\stage，缺省构建目录 qt\build-msvc。
rem 环境变量与 build-msvc.bat 相同：ARP_QT_DIR（Qt 5 msvc2019_64 前缀）、ARP_VCVARS（vcvars64.bat）。
setlocal
if "%ARP_QT_DIR%"=="" ( echo ARP_QT_DIR is not set & exit /b 2 )
if "%ARP_VCVARS%"=="" ( echo ARP_VCVARS is not set & exit /b 2 )

set "SRC=%~dp0.."
set "STAGE=%~1"
if "%STAGE%"=="" set "STAGE=%SRC%\build-msvc\stage"
set "B=%~2"
if "%B%"=="" set "B=%SRC%\build-msvc"
for %%I in ("%STAGE%") do set "STAGE=%%~fI"
for %%I in ("%B%") do set "B=%%~fI"

rem 1. 构建整树（与 build-msvc.bat 同一套配置）
call "%~dp0build-msvc.bat" "%B%"
if errorlevel 1 ( echo build failed & exit /b 1 )

rem 2. 安装到暂存目录。安装规则见 qt\cmake\products.cmake。
cmake --install "%B%" --prefix "%STAGE%"
if errorlevel 1 ( echo install failed & exit /b 1 )

rem 3. 只用暂存目录的 bin 运行，PATH 里不放 Qt 的 bin，证明安装结果自给自足。
set "PATH=%STAGE%\bin;%SystemRoot%\System32;%SystemRoot%"
set "QT_QPA_PLATFORM=offscreen"
"%STAGE%\bin\arp_studio_main.exe" --check
set "RC=%errorlevel%"
echo arp_studio_main --check exit=%RC% stage=%STAGE%
exit /b %RC%
