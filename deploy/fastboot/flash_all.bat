@echo off
setlocal EnableDelayedExpansion
:: Xiaomi Pad 5 Pro (elish) HyperOS 4 (OS4.0.6.0) + Linux 6.18.32 Fastboot Flash Script (Clean All)

set "BASE_DIR=%~dp0"
set "IMG_DIR=%BASE_DIR%images"
if /I not "%~1"=="--erase-data" (
    echo Stopped before flashing. This script wipes all user data. Back up first and explicitly pass --erase-data.
    exit /B 1
)
shift
if not exist "%IMG_DIR%\metadata.img" exit /B 1
for %%F in ("%IMG_DIR%\metadata.img") do if %%~zF EQU 0 exit /B 1
set "SERIAL="

:parse_fb_args
if "%~1"=="" goto fb_args_done
if /I "%~1"=="--no-magisk" (
    set "ELISH_NO_MAGISK=1"
    shift
    goto parse_fb_args
)
if not "%~1"=="-s" exit /B 1
if defined SERIAL exit /B 1
if "%~2"=="" exit /B 1
set "SERIAL=%~2"
shift
shift
goto parse_fb_args
:fb_args_done
:: 校验、清空及重启必须指向同一个 USB 序列号。
if not defined SERIAL set "SERIAL=%ANDROID_SERIAL%"
if defined SERIAL goto validate_serial
for /f "tokens=1,2" %%D in ('fastboot devices') do if "%%E"=="fastboot" (
    if defined SERIAL (echo Multiple devices. Specify -s SERIAL. & exit /B 1)
    set "SERIAL=%%D"
)
:validate_serial
if not defined SERIAL exit /B 1
if /I "!SERIAL!"=="unknown" exit /B 1
if "%SERIAL:~0,1%"=="-" exit /B 1
for /f "eol=- delims=abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-" %%C in ("%SERIAL%") do if not "%%C"=="" exit /B 1
for /f "tokens=1,2" %%D in ('fastboot devices') do if "%%D:%%E"=="%SERIAL%:fastboot" goto target_ready
echo Selected device not connected. Nothing flashed.
exit /B 1
:target_ready
set "FB_ONLY_ARGS=-s %SERIAL%"
set "ELISH_CLEAN_INSTALL=1"
call "%BASE_DIR%flash_all_except_storage.bat" --erase-data %FB_ONLY_ARGS%
if errorlevel 1 exit /B 1

fastboot %FB_ONLY_ARGS% erase userdata || (echo "Erase userdata error" & exit /B 1)
fastboot %FB_ONLY_ARGS% format:f2fs userdata || (echo "Format userdata error" & exit /B 1)

fastboot %FB_ONLY_ARGS% flash metadata "%IMG_DIR%\metadata.img" || (echo "Flash metadata error" & exit /B 1)

fastboot %FB_ONLY_ARGS% set_active a || fastboot %FB_ONLY_ARGS% --set-active=a || (echo "Set active slot a error" & exit /B 1)
fastboot %FB_ONLY_ARGS% continue || fastboot %FB_ONLY_ARGS% reboot || (echo "Reboot error" & exit /B 1)
exit /B 0
