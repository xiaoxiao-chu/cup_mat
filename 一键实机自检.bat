@echo off
rem Cup Mat - Hardware Auto Verification (ASCII only: cmd renders CJK in bat files unreliably)
title Cup Mat - Auto Verify
echo ==============================================
echo   Cup Mat - Hardware Auto Verification
echo   Steps: flash firmware -^> run test sequence -^> save log
echo   (All Chinese output is printed by Python)
echo ==============================================
echo.
python "%~dp0tools\auto_verify.py" --flash %*
echo.
if errorlevel 1 (
  echo [ERROR] See messages above. Common issues:
  echo         - serial port not found / occupied
  echo         - missing pyserial  ^(pip install pyserial^)
) else (
  echo [DONE] Log file saved under tools\ folder.
)
pause
