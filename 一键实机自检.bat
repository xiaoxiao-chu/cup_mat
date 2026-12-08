@echo off
chcp 65001 >nul
title 智能提醒喝水杯垫 - 一键实机自检
echo ============================================================
echo   智能提醒喝水杯垫 - 一键实机自检
echo   流程：烧录固件 -^> 自动运行验证序列 -^> 保存日志文件
echo   前提：开发板 USB 已连接电脑；Python 已装 pyserial/esptool
echo ============================================================
echo.
python "%~dp0tools\auto_verify.py" --flash
echo.
if errorlevel 1 (
  echo [错误] 请查看上方输出。常见问题：未识别串口 / 缺少 pyserial。
) else (
  echo [完成] 日志文件保存在 tools 目录（实机日志_*.txt）。
)
pause