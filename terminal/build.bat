@echo off
rem Nerdle 终端版：Windows 一键编译（MSVC 或 MinGW-w64 gcc）
rem 在 "x64 Native Tools Command Prompt for VS" 或已安装 gcc 的命令行中运行。
setlocal
set SRC=main.c app.c batch.c common.c term.c ..\core\src\*.c

where cl >nul 2>nul
if %errorlevel%==0 (
  cl /nologo /O2 /utf-8 /W3 /D_CRT_SECURE_NO_WARNINGS /I..\core\include %SRC% /Fe:nerdle.exe
  if errorlevel 1 exit /b 1
  del /q *.obj >nul 2>nul
  echo 已生成 nerdle.exe
  exit /b 0
)

where gcc >nul 2>nul
if %errorlevel%==0 (
  gcc -O2 -std=c11 -Wall -I..\core\include %SRC% -o nerdle.exe -lm
  if errorlevel 1 exit /b 1
  echo 已生成 nerdle.exe
  exit /b 0
)

echo 没有找到 cl 或 gcc。请安装 Visual Studio（含 C++ 桌面开发）或 MinGW-w64。
exit /b 1
