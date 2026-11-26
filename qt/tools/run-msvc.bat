@echo off
rem 运行一个用 build-msvc.bat 编出来的程序，把 Qt 的 bin 放进 PATH。
rem 用法：qt\tools\run-msvc.bat <exe 路径> [参数 ...]
rem 无界面自检时先 set QT_QPA_PLATFORM=offscreen。
setlocal
if "%ARP_QT_DIR%"=="" ( echo ARP_QT_DIR is not set & exit /b 2 )
for %%I in ("%~1") do set "EXE_DIR=%%~dpI"
for %%I in ("%EXE_DIR%..") do set "PARENT_DIR=%%~fI"
set "PATH=%ARP_QT_DIR%\bin;%EXE_DIR%;%PARENT_DIR%;%PATH%"
set "QT_PLUGIN_PATH=%ARP_QT_DIR%\plugins"
"%~1" %2 %3 %4 %5 %6 %7 %8 %9
exit /b %errorlevel%
