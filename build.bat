@echo off
setlocal
cd /d "%~dp0"

set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\2017\Community\VC\Auxiliary\Build\vcvars32.bat"
if not exist "%VCVARS%" (
    echo ERROR: Could not find VS 2017 vcvars32.bat
    exit /b 1
)

call "%VCVARS%"
if errorlevel 1 exit /b 1

echo.
echo === Building RTTY_Modem.exe (Win32 x86, Windows XP SP2/SP3 through Windows 11) ===
cl /nologo /W3 /O2 /MT /arch:IA32 /D_CRT_SECURE_NO_WARNINGS /D_WIN32_WINNT=0x0501 /DWINVER=0x0501 ^
   main.c rtty_dsp.c wav_io.c audio_winmm.c ^
   /Fe:RTTY_Modem.exe ^
   /link /SUBSYSTEM:WINDOWS,5.01 kernel32.lib user32.lib gdi32.lib winmm.lib comdlg32.lib comctl32.lib shell32.lib

if errorlevel 1 (
    echo BUILD FAILED.
    exit /b 1
)

del /q main.obj rtty_dsp.obj wav_io.obj audio_winmm.obj 2>nul

echo.
echo === PE Header Summary ===
dumpbin /headers RTTY_Modem.exe | findstr /C:"machine" /C:"operating system version" /C:"subsystem"

echo.
echo === Imported DLLs ===
dumpbin /imports RTTY_Modem.exe | findstr /I ".dll"

echo.
echo Build succeeded: RTTY_Modem.exe
exit /b 0
