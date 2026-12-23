@echo off
setlocal EnableDelayedExpansion
:: Xiaomi Pad 5 Pro (elish) HyperOS 4 (OS4.0.6.0) + Linux 6.18.32 Fastboot Flash Script (Keep User Storage)
:: CLI: flash_all_except_storage.bat --keep-data -s <serial> [--no-magisk]

set "BASE_DIR=%~dp0"
set "IMG_DIR=%BASE_DIR%images"
set "NO_MAGISK=%ELISH_NO_MAGISK%"
if "%NO_MAGISK%"=="" set "NO_MAGISK=0"
set "FB_ARGS="
set "REQUESTED="
set "KEEP_DATA=0"
set "CLEAN=0"
if /I "%ELISH_CLEAN_INSTALL%:%~1"=="1:--erase-data" (
    set "CLEAN=1"
    shift
)

:parse_args
if "%~1"=="" goto args_done
if /I "%~1"=="--keep-data" (
    set "KEEP_DATA=1"
    shift
    goto parse_args
)
if /I "%~1"=="--from-v3" (
    set "KEEP_DATA=1"
    shift
    goto parse_args
)
if "%~1"=="-s" (
    if "%~2"=="" exit /B 1
    if defined REQUESTED exit /B 1
    set "REQUESTED=%~2"
    shift
    shift
    goto parse_args
)
if /I "%~1"=="--no-magisk" (
    set "NO_MAGISK=1"
    shift
    goto parse_args
)
echo Stopped before flashing. Use only --keep-data, -s SERIAL and --no-magisk.
exit /B 1
:args_done
if not defined REQUESTED set "REQUESTED=%ANDROID_SERIAL%"
if not defined REQUESTED goto serial_checked
if /I "!REQUESTED!"=="unknown" exit /B 1
if "%REQUESTED:~0,1%"=="-" exit /B 1
for /f "eol=- delims=abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-" %%C in ("%REQUESTED%") do if not "%%C"=="" exit /B 1
set "FB_ARGS=-s %REQUESTED%"
:serial_checked

if "%KEEP_DATA%%CLEAN%"=="11" (
    echo Stopped before flashing. Do not use the clean script with --keep-data.
    exit /B 1
)
if "%KEEP_DATA%%CLEAN%"=="00" (
    echo Stopped before flashing. Back up first, unlock Android and confirm with --keep-data.
    exit /B 1
)

if "%CLEAN%"=="1" (
    if not defined FB_ARGS exit /B 1
    set "FB_PATH="
    for /f "delims=" %%F in ('where fastboot.exe') do if not defined FB_PATH set "FB_PATH=%%~dpF"
    if not defined FB_PATH exit /B 1
    if not exist "!FB_PATH!make_f2fs.exe" (echo Install complete Platform-Tools with make_f2fs.exe. & exit /B 1)
    fastboot %FB_ARGS% getvar partition-type:userdata 2>&1 | findstr /r /c:"^partition-type:userdata: *[^ ]" || (echo Cannot confirm userdata type. & exit /B 1)
    fastboot %FB_ARGS% getvar partition-size:userdata 2>&1 | findstr /r /c:"^partition-size:userdata: *[^ ]" || (echo Cannot confirm userdata size. & exit /B 1)
)

:: 2. Resolve Linux 6.18.32 boot images (boot.img = Magisk v31.1, boot_noroot.img = no-root)
if "%NO_MAGISK%"=="1" (
    set "BOOT_IMG=%IMG_DIR%\boot_noroot.img"
) else (
    set "BOOT_IMG=%IMG_DIR%\boot.img"
)
set "DTBO_IMG=%IMG_DIR%\dtbo.img"
set "VBOOT_IMG=%IMG_DIR%\vendor_boot.img"

for %%F in ("%IMG_DIR%\vbmeta.img" "%IMG_DIR%\vbmeta_system.img" "%BOOT_IMG%" "%VBOOT_IMG%" "%DTBO_IMG%" "%IMG_DIR%\super.img") do (
    if not exist "%%~F" (
        echo Missing required image: %%~F
        exit /B 1
    )
    if "%%~zF"=="0" (
        echo Empty required image: %%~F
        exit /B 1
    )
)

:: 保数据入口先检查运行中的认证服务，再锁定同一 USB 设备。
if "%KEEP_DATA%"=="1" (
    if not exist "%BASE_DIR%check-upgrade.sh" exit /B 1
    for %%F in ("%BASE_DIR%check-upgrade.sh") do if %%~zF EQU 0 exit /B 1
    where fastboot.exe >nul || exit /B 1
    set "SERIAL="
    for /f "delims=" %%S in ('adb %FB_ARGS% get-serialno ^| findstr /r /x "[a-zA-Z0-9][a-zA-Z0-9_-]*"') do set "SERIAL=%%S"
    if not defined SERIAL exit /B 1
    if /I "!SERIAL!"=="unknown" exit /B 1
    if defined REQUESTED if not "!SERIAL!"=="%REQUESTED%" exit /B 1
    set "FB_ARGS=-s !SERIAL!"
)
if "%KEEP_DATA%"=="1" (
    set "CHECK_LAST="
    set "ADB_OK="
    for /f "delims=" %%L in ('adb %FB_ARGS% shell -T sh ^< "%BASE_DIR%check-upgrade.sh" ^&^& echo ELISH_ADB_OK') do (
        if "%%L"=="ELISH_ADB_OK" (
            set "ADB_OK=1"
        ) else (
            set "CHECK_LAST=%%L"
            echo %%L
        )
    )
    if not defined ADB_OK exit /B 1
    if not "!CHECK_LAST!"=="ELISH_KEEP_DATA_CHECK_OK" (echo Incomplete upgrade check. Not rebooting. & exit /B 1)
    adb !FB_ARGS! reboot bootloader || exit /B 1
    for /L %%N in (1,1,60) do (
        for /f "tokens=1,2" %%D in ('fastboot devices') do if "%%D:%%E"=="!SERIAL!:fastboot" goto device_ready
        timeout /t 1 /nobreak >nul
    )
    echo Fastboot device not found. Nothing flashed. Check drivers and cable, then hold Power to restart.
    exit /B 1
)
:device_ready
fastboot %FB_ARGS% getvar product 2>&1 | findstr /r /c:"^product: *elish$" || (echo Mismatching image and device & exit /B 1)
fastboot %FB_ARGS% getvar unlocked 2>&1 | findstr /r /c:"^unlocked: *yes$" || (echo Cannot confirm unlocked bootloader. Stopped before flashing. & exit /B 1)
if "%KEEP_DATA%"=="1" (
    fastboot %FB_ARGS% getvar current-slot 2>&1 | findstr /r /c:"^current-slot: *a$" || (echo Cannot confirm slot A. Do not switch slots. & exit /B 1)
)

:: 3. Flash vbmeta_a/b and vbmeta_system_a/b (flags=0x00000003)
fastboot %FB_ARGS% flash vbmeta_a "%IMG_DIR%\vbmeta.img" || (echo "Flash vbmeta_a error" & exit /B 1)
fastboot %FB_ARGS% flash vbmeta_b "%IMG_DIR%\vbmeta.img" || (echo "Flash vbmeta_b error" & exit /B 1)
fastboot %FB_ARGS% flash vbmeta_system_a "%IMG_DIR%\vbmeta_system.img" || (echo "Flash vbmeta_system_a error" & exit /B 1)
fastboot %FB_ARGS% flash vbmeta_system_b "%IMG_DIR%\vbmeta_system.img" || (echo "Flash vbmeta_system_b error" & exit /B 1)

:: 4. Flash Linux 6.18.32 kernel chain to slot A
fastboot %FB_ARGS% flash dtbo_a "!DTBO_IMG!" || (echo "Flash dtbo_a error" & exit /B 1)
fastboot %FB_ARGS% flash vendor_boot_a "!VBOOT_IMG!" || (echo "Flash vendor_boot_a error" & exit /B 1)
fastboot %FB_ARGS% flash boot_a "!BOOT_IMG!" || (echo "Flash boot_a error" & exit /B 1)

:: 5. Flash super dynamic partitions
fastboot %FB_ARGS% flash super "%IMG_DIR%\super.img" || (echo "Flash super error" & exit /B 1)

:: 6. Set active slot A and reboot
fastboot %FB_ARGS% set_active a || fastboot %FB_ARGS% --set-active=a || (echo "Set active slot a error" & exit /B 1)
if "%CLEAN%"=="0" (
    fastboot %FB_ARGS% continue || fastboot %FB_ARGS% reboot || (echo "Reboot error" & exit /B 1)
)
exit /B 0
