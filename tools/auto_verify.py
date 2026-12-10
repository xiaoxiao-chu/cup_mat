#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
智能提醒喝水杯垫 —— 实机自动验证脚本

自动完成：探测串口 ->（可选烧录）-> 复位芯片 -> 按序列发送测试命令 -> 采集全部输出。
结果保存在本脚本所在目录的 实机日志_YYYYMMDD_HHMMSS.txt（UTF-8 文本）。

用法：
    python auto_verify.py             # 仅验证（不烧录）
    python auto_verify.py --flash     # 先烧录 firmware_release 下的固件，再验证
    python auto_verify.py --port COM6 # 指定串口

本板（ESP32 克隆板）串口脾气：
    - 打开时必须 DTR=0、RTS=0（拉高会把芯片按在复位态）；
    - 需要 RTS 复位脉冲（高 0.15s 再拉低）才能从烧录后的下载模式启动。
    - 烧录后不要用 idf.py monitor 看日志，用本脚本或 uart_term.py。
"""
import argparse
import datetime
import os
import subprocess
import sys
import time

try:
    # 控制台/重定向统一 UTF-8，避免中文输出乱码（Python 3.7+）
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    sys.stderr.reconfigure(encoding="utf-8", errors="replace")
except Exception:
    pass

try:
    import serial
    import serial.tools.list_ports
except ImportError:
    print("缺少 pyserial，请先在命令行运行：pip install pyserial")
    sys.exit(1)

BAUD = 115200


def open_port(port):
    s = serial.Serial()
    s.port = port
    s.baudrate = BAUD
    s.timeout = 0.1
    s.dtr = False   # 本板极性：必须低
    s.rts = False
    s.open()
    return s


def find_port(explicit=None):
    if explicit:
        return explicit
    ports = [p.device for p in serial.tools.list_ports.comports()]
    ports.sort(key=lambda d: (0 if d.upper() == "COM6" else 1, d))
    for dev in ports:
        try:
            s = open_port(dev)
            s.close()
            return dev
        except Exception:
            continue
    return None


def reset_chip(s):
    """RTS 复位脉冲（本板需要）"""
    s.rts = True
    time.sleep(0.15)
    s.rts = False
    time.sleep(1.2)


def log_write(f, text):
    f.write(text)
    f.flush()


def collect(s, f, title, seconds):
    print("\n----- %s -----" % title)
    log_write(f, "\n===== [%s] =====\n" % title)
    end = time.time() + seconds
    while time.time() < end:
        data = s.read(4096)
        if data:
            log_write(f, data.decode("utf-8", errors="replace"))


def send(s, cmd):
    print(">>> 发送命令: %s" % cmd)
    s.write(cmd.encode())


def do_flash(port):
    base = os.path.join(os.path.dirname(os.path.abspath(__file__)), "firmware_release")
    boot = os.path.join(base, "bootloader.bin")
    part = os.path.join(base, "partition-table.bin")
    app = os.path.join(base, "cup_mat_fw.bin")
    for p in (boot, part, app):
        if not os.path.exists(p):
            print("缺少固件文件：%s" % p)
            return False
    cmd = [sys.executable, "-m", "esptool", "--chip", "esp32", "-p", port, "-b", "460800",
           "--before", "default_reset", "--after", "no_reset",
           "write_flash", "--flash_mode", "dio", "--flash_freq", "40m", "--flash_size", "4MB",
           "0x1000", boot, "0x8000", part, "0x10000", app]
    print("烧录中……")
    r = subprocess.run(cmd)
    return r.returncode == 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--flash", action="store_true", help="先烧录固件")
    ap.add_argument("--port", default=None, help="串口名，如 COM6")
    args = ap.parse_args()

    port = find_port(args.port)
    if not port:
        print("未找到可用串口：请确认开发板 USB 已连接、驱动已安装（CP210x/CH340）")
        return 1
    print("使用串口：%s" % port)

    if args.flash:
        if not do_flash(port):
            print("烧录失败，请检查接线与串口占用")
            return 1
        print("烧录完成")

    stamp = datetime.datetime.now().strftime("%Y%m%d_%H%M%S")
    log_path = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                            "实机日志_%s.txt" % stamp)
    with open(log_path, "w", encoding="utf-8") as f:
        log_write(f, "智能提醒喝水杯垫 实机自动验证日志\n时间：%s\n串口：%s\n"
                  % (datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S"), port))
        try:
            s = open_port(port)
        except Exception as e:
            print("打开串口失败：%s" % e)
            return 1

        try:
            s.reset_input_buffer()
            reset_chip(s)
            collect(s, f, "1. 开机日志（初始化 + 开机音效 + 蓝牙广播）", 15)
            send(s, "v")
            collect(s, f, "2. 外设自检 v（七项，含屏幕闪烁）", 20)
            send(s, "s")
            collect(s, f, "3. 状态查询 s", 2)
            send(s, "p")
            collect(s, f, "4. 模拟放杯 p（倒计时进行中）", 12)
            send(s, "s")
            collect(s, f, "5. 状态查询 s（应已进入提醒中）", 2)
            send(s, "b")
            collect(s, f, "6. 试听提示音 b", 3)
            send(s, "n")
            collect(s, f, "7. 网络状态 n", 2)
            send(s, "w")
            collect(s, f, "8. 刷新天气 w（未配 WiFi 会失败，属预期）", 15)
            send(s, "r")
            collect(s, f, "9. 模拟取杯 r", 3)
            send(s, "s")
            collect(s, f, "10. 最终状态 s", 2)
        except KeyboardInterrupt:
            print("\n用户中断")
        finally:
            s.close()
        log_write(f, "\n===== 验证序列结束 =====\n")

    print("\n完成！日志已保存：\n%s" % log_path)
    return 0


if __name__ == "__main__":
    sys.exit(main())