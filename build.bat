@echo off
cd /d "%~dp0"
if not defined VCPKG_ROOT set "VCPKG_ROOT=%~dp0vcpkg"
if not exist "%VCPKG_ROOT%\scripts\buildsystems\vcpkg.cmake" (
 echo Set VCPKG_ROOT or install vcpkg here. See README.txt
 pause
 exit /b 1
)
cmake -S . -B build -A x64 "-DCMAKE_TOOLCHAIN_FILE=%VCPKG_ROOT%\scripts\buildsystems\vcpkg.cmake" && cmake --build build --config Release && build\Release\SMTP6.exe
pause
