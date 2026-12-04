@echo off
setlocal
python -B "%~dp0tools\hostview.py" play --backend windows %*
set "hostview_exit=%errorlevel%"
if not "%hostview_exit%"=="0" pause
exit /b %hostview_exit%
