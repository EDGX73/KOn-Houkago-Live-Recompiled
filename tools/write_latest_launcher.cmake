# POST_BUILD for kon_boot_probe. Keep the same shortcut across builds.
# Usage: cmake -DROOT=<project> -DEXE=<path to kon_boot_probe.exe> -P this_file
if(NOT EXISTS "${EXE}")
    message(FATAL_ERROR "Missing executable: ${EXE}")
endif()
file(RELATIVE_PATH exe "${ROOT}" "${EXE}")
string(REPLACE "/" "\\" exe "${exe}")
file(CONFIGURE OUTPUT "${ROOT}/Jugar.cmd" CONTENT [=[
@echo off
setlocal DisableDelayedExpansion
set "language="
set "renderer="
set "hold=--hold-on-stop 300000"
:args
if "%~1"=="" goto run
if /I "%~1"=="en" (
    set "language=--language en"
) else if /I "%~1"=="ja" (
    set "language=--language ja"
) else if /I "%~1"=="vulkan" (
    set "renderer=--vulkan --vulkan-resident-batch"
) else if /I "%~1"=="texturas" (
    set "renderer=--vulkan --vulkan-resident-batch"
    set "hold="
) else (
    echo Uso: %~nx0 [en^|ja] [vulkan^|texturas]
    echo Sin opciones se usan los ajustes del juego.
    if "%~1"=="/?" exit /b 0
    exit /b 2
)
shift /1
goto args
:run
pushd "%~dp0" || exit /b 1
"%~dp0@exe@" --root "%~dp0." %language% --window %renderer% %hold%
set "result=%errorlevel%"
popd
if not defined hold pause
exit /b %result%
]=] @ONLY NEWLINE_STYLE CRLF)
