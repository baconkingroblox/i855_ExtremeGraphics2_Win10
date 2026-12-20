@echo off
setlocal
set "ROOT=%~dp0"
if not defined VCVARS32 set "VCVARS32=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat"
if exist "%VCVARS32%" call "%VCVARS32%" >nul
if not exist "%ROOT%build" mkdir "%ROOT%build"
cd /d "%ROOT%build"
cl /nologo /LD /O2 /MT /W3 /D_CRT_SECURE_NO_WARNINGS /arch:SSE2 /fp:fast ^
   ..\i855gl_hw.c ..\i855gl_tnl.c ..\i855gl_api.c ..\i855gl_stubs.c ..\i855gl_wgl.c ^
   /Fe:opengl32.dll /link /DEF:..\opengl32.def user32.lib gdi32.lib
if errorlevel 1 exit /b 1
cl /nologo /LD /O2 /MT /W3 /D_CRT_SECURE_NO_WARNINGS /arch:SSE2 /fp:fast ^
   ..\i855gl_hw.c ..\i855gl_tnl.c ..\i855gl_api.c ..\i855gl_wgl.c ..\i855gl_icd.c ^
   /Fe:i855gl32.dll /link /DEF:..\i855gl32.def user32.lib gdi32.lib
if errorlevel 1 exit /b 1
cl /nologo /LD /O2 /MT /W3 ..\i855gl_agent.c /Fe:i855gl_agent.dll
if errorlevel 1 exit /b 1
cl /nologo /O2 /MT /W3 /D_CRT_SECURE_NO_WARNINGS /arch:SSE2 /fp:fast ^
   ..\glbench.c /Fe:glbench.exe /link user32.lib gdi32.lib opengl32.lib
if errorlevel 1 exit /b 1
cl /nologo /O2 /MT /W3 ..\i855info.c /Fe:i855info.exe /link user32.lib gdi32.lib
if errorlevel 1 exit /b 1
cl /nologo /O2 /MT /W3 /D_CRT_SECURE_NO_WARNINGS /arch:SSE2 /fp:fast ^
   ..\i855play.c /Fe:i855play.exe /link user32.lib gdi32.lib winmm.lib
if errorlevel 1 exit /b 1
cl /nologo /O2 /MT /W3 /D_CRT_SECURE_NO_WARNINGS /arch:SSE2 /fp:fast ^
   ..\hzdemo.c /Fe:hzdemo.exe /link user32.lib gdi32.lib
if errorlevel 1 exit /b 1
cl /nologo /O2 /MT /W3 /D_CRT_SECURE_NO_WARNINGS /arch:SSE2 /fp:fast ^
   ..\hzdemo3d.c /Fe:hzdemo3d.exe /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib opengl32.lib
exit /b %errorlevel%
