@echo off
rem 构建整树，用 cpack 生成 ZIP（内容就是安装布局），解压到暂存目录，再用解压出来的 bin 运行 arp_studio --check（offscreen）。
rem 用法：qt\tools\package-msvc.bat [暂存目录] [构建目录]
rem 缺省暂存目录 qt\build-msvc\stage，缺省构建目录 qt\build-msvc。ZIP 落在构建目录里，名字是 arp3000-<版本>-win64.zip。
rem 同一处另有 arp3000-<版本>-win64-symbols.zip：各程序的 PDB，不进产品包，分析现场的崩溃转储时用。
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

rem 2. 用 cpack 生成 ZIP。安装规则见 qt\cmake\products.cmake，CPack 配置见 qt\CMakeLists.txt。
pushd "%B%"
cpack -G ZIP -C Release
set "PACK_RC=%errorlevel%"
popd
if not "%PACK_RC%"=="0" ( echo cpack failed & exit /b 1 )

rem 3. 解压 ZIP 到暂存目录：验证的是产物本身，不是另外一次安装。
set "ZIP="
for %%F in ("%B%\arp3000-*-win64.zip") do set "ZIP=%%~fF"
if "%ZIP%"=="" ( echo no arp3000 ZIP in %B% & exit /b 1 )

rem 3b. 符号包：单独装出 symbols 组件（qt\cmake\products.cmake），打成 <产品包名>-symbols.zip。
set "SYMSTAGE=%B%\symbols-stage"
if exist "%SYMSTAGE%" rmdir /s /q "%SYMSTAGE%"
cmake --install "%B%" --config Release --component symbols --prefix "%SYMSTAGE%"
if errorlevel 1 ( echo symbols install failed & exit /b 1 )
set "SYMZIP=%ZIP:.zip=-symbols.zip%"
if exist "%SYMZIP%" del "%SYMZIP%"
tar -a -cf "%SYMZIP%" -C "%SYMSTAGE%" symbols
if errorlevel 1 ( echo symbols zip failed & exit /b 1 )
if not exist "%STAGE%" mkdir "%STAGE%"
tar -xf "%ZIP%" -C "%STAGE%"
if errorlevel 1 ( echo unzip failed & exit /b 1 )
set "APP="
for /d %%D in ("%STAGE%\arp3000-*-win64") do set "APP=%%~fD"
if "%APP%"=="" ( echo extracted tree not found in %STAGE% & exit /b 1 )

rem 4. 只用解压出来的 bin 运行，PATH 里不放 Qt 的 bin，证明产物自给自足。
set "PATH=%APP%\bin;%SystemRoot%\System32;%SystemRoot%"
set "QT_QPA_PLATFORM=offscreen"
"%APP%\bin\arp_studio.exe" --check
set "RC=%errorlevel%"
echo arp_studio --check exit=%RC% zip=%ZIP% symbols=%SYMZIP% tree=%APP%
if not "%RC%"=="0" exit /b %RC%
"%APP%\bin\arp_maint.exe" --check
set "RC=%errorlevel%"
echo arp_maint --check exit=%RC%
exit /b %RC%
