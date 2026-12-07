@echo off
rem Baut die C-Bruecke native\build\cressql_sqlite.dll (Windows, x64, MSVC).
rem   native\build.cmd
rem Liegt die SQLite-Amalgamation in native\sqlite\ (sqlite3.c und sqlite3.h), wird sie
rem eingebunden; sonst wird gegen die SQLite von Windows gebunden (winsqlite3.dll, ab
rem Windows 10; Header und winsqlite3.lib kommen aus dem Windows SDK).
rem cressql_mysql.dll braucht beim Bauen nichts von MySQL: sie laedt libmysql.dll bzw.
rem libmariadb.dll erst beim Verbinden.
rem Ist cl nicht im Suchpfad, wird die Umgebung von Visual Studio ueber vswhere geladen.
setlocal

set "here=%~dp0"
set "here=%here:~0,-1%"
set "out=%here%\build"

where cl >nul 2>nul
if errorlevel 1 call :msvc
where cl >nul 2>nul
if errorlevel 1 (
    echo Cannot find cl.exe; run from a developer command prompt or install Visual Studio with the C++ tools. 1>&2
    exit /b 1
)

if not exist "%out%" mkdir "%out%"
set "flags=/nologo /std:c11 /O2 /LD /utf-8 /W3 /D_CRT_SECURE_NO_WARNINGS"

if exist "%here%\sqlite\sqlite3.c" (
    echo with the SQLite amalgamation from native\sqlite
    cl %flags% /DCSQ_HAVE_SQLITE3_H /DSQLITE_THREADSAFE=1 /I "%here%\sqlite" "%here%\cressql_sqlite.c" "%here%\sqlite\sqlite3.c" /Fo"%out%\\" /Fe"%out%\cressql_sqlite.dll"
) else (
    echo with the SQLite of Windows ^(winsqlite3.dll^)
    cl %flags% /DCSQ_WINSQLITE "%here%\cressql_sqlite.c" /Fo"%out%\\" /Fe"%out%\cressql_sqlite.dll" /link winsqlite3.lib
)
if errorlevel 1 exit /b 1
echo Built %out%\cressql_sqlite.dll

cl %flags% "%here%\cressql_mysql.c" /Fo"%out%\\" /Fe"%out%\cressql_mysql.dll"
if errorlevel 1 exit /b 1
echo Built %out%\cressql_mysql.dll
exit /b 0

:msvc
set "vswhere=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%vswhere%" exit /b 0
for /f "usebackq delims=" %%i in (`"%vswhere%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "vsdir=%%i"
if not defined vsdir exit /b 0
call "%vsdir%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
exit /b 0
