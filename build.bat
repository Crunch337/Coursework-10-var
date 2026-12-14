@echo off
chcp 65001 > nul
cd /d "%~dp0"

echo Настройка и сборка проекта через CMake...
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
if errorlevel 1 goto :error

cmake --build build --config Release --parallel
if errorlevel 1 goto :error

echo [УСПЕХ] Программа собрана: build\bin\store_sim.exe
exit /b 0

:error
echo [ОШИБКА] Сборка не удалась. Убедитесь, что CMake и компилятор C++17 доступны в PATH.
exit /b 1
