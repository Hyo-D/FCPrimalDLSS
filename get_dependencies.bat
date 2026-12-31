@echo off
rem Downloads what the mod is built with, from the official repositories, into third_party (needs git).
setlocal
cd /d "%~dp0"
if not exist third_party mkdir third_party
call :get DLSS v310.9.16 https://github.com/NVIDIA/DLSS "/include/ /lib/Windows_x86_64/x64/ /lib/Windows_x86_64/rel/nvngx_dlss.dll /LICENSE.txt" || exit /b 1
call :get Streamline v2.14.16 https://github.com/NVIDIA-RTX/Streamline "/include/ /license.txt" || exit /b 1
call :get imgui v1.93.1 https://github.com/ocornut/imgui "/*.cpp /*.h /LICENSE.txt /backends/imgui_impl_dx11.*" || exit /b 1
echo OK
exit /b 0

:get
if exist third_party\%1\.git exit /b 0
git -c advice.detachedHead=false clone --quiet --depth 1 --branch %2 --filter=blob:none --no-checkout %3 third_party\%1 || exit /b 1
git -C third_party\%1 sparse-checkout set --no-cone %~4 || exit /b 1
git -C third_party\%1 -c advice.detachedHead=false checkout --quiet
exit /b %errorlevel%
