@echo off
chcp 65001 > nul
cd /d "%~dp0"

set "EXE=build\bin\store_sim.exe"
if not exist "%EXE%" (
    echo Исполняемый файл не найден. Выполняю сборку...
    call build.bat
    if errorlevel 1 exit /b 1
)

echo Запуск программы...
"%EXE%" %*
