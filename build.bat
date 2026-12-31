@echo off
setlocal
cd /d "%~dp0"
set "PATH=%PATH%;%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
for /f "usebackq delims=" %%i in (`vswhere.exe -latest -products * -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
if not exist build\obj mkdir build\obj
if not exist build\test mkdir build\test
if not exist build\obj_test mkdir build\obj_test
del /q build\obj\*.obj build\obj_test\*.obj 2>nul
if not exist third_party\imgui\imgui.h echo Run get_dependencies.bat first& exit /b 1
set SDK=third_party\DLSS
set IMGUI=third_party\imgui
if not exist build\imgui mkdir build\imgui
if not exist build\imgui\imgui.obj cl /nologo /O2 /MT /EHsc /std:c++17 /MP /DNDEBUG /I %IMGUI% /c %IMGUI%\imgui.cpp %IMGUI%\imgui_draw.cpp %IMGUI%\imgui_tables.cpp %IMGUI%\imgui_widgets.cpp %IMGUI%\backends\imgui_impl_dx11.cpp /Fo:build\imgui\ || exit /b 1
fxc /nologo /T cs_5_0 /E main /O3 /Vn sharpen_shader /Fh build\obj\sharpen_shader.h src\sharpen.hlsl >nul || exit /b 1
fxc /nologo /T cs_5_0 /E main /O3 /Vn stretch_shader /Fh build\obj\stretch_shader.h src\stretch.hlsl >nul || exit /b 1
cl /nologo /O2 /MT /EHsc /std:c++17 /W4 /utf-8 /I build\obj /external:I %IMGUI% /external:I %IMGUI%\backends /wd4324 /MP /DNDEBUG /external:W0 /external:I %SDK%\include /external:I third_party\Streamline\include /c src\*.cpp /Fo:build\obj\ || exit /b 1
link /nologo /DLL /DEF:src\exports.def /OUT:build\dinput8.dll build\obj\*.obj build\imgui\*.obj %SDK%\lib\Windows_x86_64\x64\nvsdk_ngx_s.lib d3d11.lib dxgi.lib dxguid.lib user32.lib advapi32.lib shell32.lib ole32.lib wintrust.lib crypt32.lib || exit /b 1
rem The same mod for the tests, which can also be told what to do by environment variables
cl /nologo /O2 /MT /EHsc /std:c++17 /W4 /utf-8 /I build\obj /external:I %IMGUI% /external:I %IMGUI%\backends /wd4324 /MP /DNDEBUG /DFOR_TESTS /external:W0 /external:I %SDK%\include /external:I third_party\Streamline\include /c src\*.cpp test\test_pictures.cpp /Fo:build\obj_test\ || exit /b 1
link /nologo /DLL /DEF:src\exports.def /OUT:build\test\dinput8.dll build\obj_test\*.obj build\imgui\*.obj %SDK%\lib\Windows_x86_64\x64\nvsdk_ngx_s.lib d3d11.lib dxgi.lib dxguid.lib user32.lib advapi32.lib shell32.lib ole32.lib wintrust.lib crypt32.lib || exit /b 1
cl /nologo /O2 /MT /EHsc /std:c++17 /W4 /DDIRECTINPUT_VERSION=0x0800 test\stand_in.cpp /Fo:build\test\ /Fe:build\test\FCPrimal.exe /link d3d11.lib d3dcompiler.lib dinput8.lib dxguid.lib user32.lib || exit /b 1
cl /nologo /MT /EHsc /std:c++17 /W4 /utf-8 test\cards.cpp src\graphics_card.cpp /Fo:build\test\ /Fe:build\test\cards.exe /link dxguid.lib >nul || exit /b 1
if not exist build\test\nvngx_dlss.dll copy %SDK%\lib\Windows_x86_64\rel\nvngx_dlss.dll build\test\ >nul
echo OK
