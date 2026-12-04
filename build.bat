@echo off
rem Builds build\gpu-checkup.exe with the CUDA Toolkit and the MSVC compiler.
rem
rem   build.bat           for the GPU(s) in this PC (-arch=native, fastest build)
rem   build.bat release   for every major GPU generation (an .exe you can share)
rem
rem Needs: CUDA Toolkit 11.6 or newer, and Visual Studio 2019/2022 or the
rem "Build Tools for Visual Studio" with the "Desktop development with C++" workload.
setlocal EnableExtensions
cd /d "%~dp0"

rem ---- find nvcc
where nvcc >nul 2>nul && goto have_nvcc
if defined CUDA_PATH if exist "%CUDA_PATH%\bin\nvcc.exe" set "PATH=%CUDA_PATH%\bin;%PATH%"
where nvcc >nul 2>nul && goto have_nvcc
echo [build] nvcc was not found. Install the CUDA Toolkit from https://developer.nvidia.com/cuda-downloads
exit /b 1
:have_nvcc

rem ---- find the MSVC compiler (cl.exe)
where cl >nul 2>nul && goto have_cl
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto no_vs
set "VSINSTALL="
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSINSTALL=%%i"
if not defined VSINSTALL goto no_vs
call "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat" >nul
where cl >nul 2>nul && goto have_cl
:no_vs
echo [build] The MSVC C++ compiler was not found. Install Visual Studio or "Build Tools for Visual Studio"
echo         with the "Desktop development with C++" workload, then run this again.
exit /b 1
:have_cl

set "ARCH=-arch=native"
if /i "%~1"=="release" set "ARCH=-arch=all-major"

if not exist build mkdir build
echo [build] nvcc %ARCH%
nvcc -O3 -std=c++17 %ARCH% -Wno-deprecated-gpu-targets ^
  -DGPUCHECK_HAVE_CUDA=1 -DNOMINMAX -DWIN32_LEAN_AND_MEAN -D_CRT_SECURE_NO_WARNINGS ^
  -Xcompiler /std:c++17,/EHsc,/W3,/utf-8 -Isrc ^
  src\backend_cuda.cu src\backend_common.cpp src\backend_sim.cpp src\checks.cpp src\checks_common.cpp src\checks_device.cpp ^
  src\checks_heat.cpp src\checks_perf.cpp src\checks_vram.cpp src\common.cpp src\compare.cpp ^
  src\eventlog.cpp src\gpu_db.cpp src\json.cpp src\main.cpp src\options.cpp src\platform.cpp src\report.cpp ^
  src\telemetry.cpp src\telemetry_nvml.cpp src\nvapi_thermal.cpp src\telemetry_sim.cpp ^
  -o build\gpu-checkup.exe -lwevtapi -lshell32
if errorlevel 1 (
  echo [build] Build failed.
  exit /b 1
)
echo [build] Done: build\gpu-checkup.exe
echo [build] Try:  build\gpu-checkup.exe --quick
exit /b 0
