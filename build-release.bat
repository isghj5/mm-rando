@echo off
rem Builds both the standalone GUI (MMR.UI) and the CLI (MMR.CLI) in one go.
rem Usage: build-release.bat [Release|Debug]   (default: Release)
setlocal
cd /d "%~dp0"

set "CONFIG=Release"
if not "%~1"=="" set "CONFIG=%~1"

echo ==================================================
echo  Building UI  (%CONFIG%)
echo ==================================================
dotnet build "MMR.UI\MMR.UI.csproj" -c "%CONFIG%" --nologo -v minimal
if errorlevel 1 goto :error
echo   -^> output: "%~dp0MMR.UI\bin\%CONFIG%\net5.0-windows"
echo.

echo ==================================================
echo  Building CLI (%CONFIG%)
echo ==================================================
dotnet build "MMR.CLI\MMR.CLI.csproj" -c "%CONFIG%" --nologo -v minimal
if errorlevel 1 goto :error
echo   -^> output: "%~dp0MMR.CLI\bin\%CONFIG%\net5.0"
echo.

echo Both targets built successfully.
exit /b 0

:error
echo.
echo BUILD FAILED. See errors above.
exit /b 1
