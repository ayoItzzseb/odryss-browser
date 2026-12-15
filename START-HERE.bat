@echo off
rem ============================================================
rem  ODRYSS - first-run setup. Double-click this file.
rem
rem  Fetches CEF + SQLite + filter lists, compiles the browser,
rem  runs the unit tests and offers to launch ODRYSS.
rem
rem  Full log is written to build\bootstrap.log - send that file
rem  back if anything fails.
rem ============================================================
setlocal
title ODRYSS first-run setup

echo.
echo   ODRYSS first-run setup
echo   ----------------------
echo   This will: check prerequisites, download dependencies, build the
echo   browser and offer to launch it. First run needs Visual Studio 2022 or 2026
echo   with the "Desktop development with C++" workload installed.
echo.
echo   Repo folder: %~dp0
echo.

powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\bootstrap.ps1" %*
set EXITCODE=%ERRORLEVEL%

echo.
if not %EXITCODE%==0 (
  echo   Setup FAILED. Please send back the log file:
  echo     %~dp0build\bootstrap.log
) else (
  echo   Setup finished successfully.
)
echo.
echo   Press any key to close this window...
pause >nul
endlocal
exit /b %EXITCODE%
