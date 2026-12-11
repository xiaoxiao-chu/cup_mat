#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
智能提醒喝水杯垫 —— 实机自动验证脚本

自动完成：探测串口 ->（可选烧录）-> 复位芯片 -> 按序列发送测试命令 -> 采集全部输出。
结果保存在本脚本所在目录的 实机日志_YYYYMMDD_HHMMSS.txt（UTF-8 文本）。

用法：
    python auto_verify.py             # 仅验证（不烧录）
    python auto_verify.py --flash     # 校验并烧录 firmware/build/release，再采集日志
    python auto_verify.py --check-package # 只检查烧录包及源码，不打开串口
    python auto_verify.py --port COM6 # 指定串口

本板（ESP32 克隆板）串口脾气：
    - 打开时必须 DTR=0、RTS=0（拉高会把芯片按在复位态）；
    - 需要 RTS 复位脉冲（高 0.15s 再拉低）才能从烧录后的下载模式启动。
    - 烧录后不要用 idf.py monitor 看日志，用本脚本或 uart_term.py。
"""
import argparse
import datetime
import os
from pathlib import Path
import subprocess
import sys
import time

from firmware_release import FIRMWARE, verify_release

try:
    # 控制台/重定向统一 UTF-8，避免中文输出乱码（Python 3.7+）
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    sys.stderr.reconfigure(encoding="utf-8", errors="replace")
except Exception:
    pass

serial = None  # 仅在实际串口操作时加载，离线包校验不依赖 pyserial。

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


def do_flash(port, base):
    manifest = verify_release(base, require_current=True)
    settings = manifest["flash_settings"]
    cmd = [sys.executable, "-m", "esptool", "--chip", "esp32", "-p", port, "-b", "460800",
           "--before", "default_reset", "--after", "no_reset",
           "write_flash", "--flash_mode", settings["flash_mode"], "--flash_freq", settings["flash_freq"],
           "--flash_size", settings["flash_size"]]
    for asset in sorted(manifest["assets"], key=lambda item: int(item["offset"], 16)):
        cmd.extend([asset["offset"], str(Path(base) / asset["file"])])
    print("烧录中……")
    r = subprocess.run(cmd)
    return r.returncode == 0


def main():
    global serial
    ap = argparse.ArgumentParser()
    ap.add_argument("--flash", action="store_true", help="先烧录固件")
    ap.add_argument("--port", default=None, help="串口名，如 COM6")
    ap.add_argument("--release-dir", type=Path, default=FIRMWARE / "build/release", help="带 manifest.json 的主固件包")
    ap.add_argument("--check-package", action="store_true", help="只校验烧录文件和当前源码，不连接设备")
    ap.add_argument("--wait-seconds", type=int, default=12, help="放杯后采集秒数；正式默认45分钟，不自动判定提醒通过")
    args = ap.parse_args()

    if args.wait_seconds < 1:
        ap.error("--wait-seconds 必须大于0")
    if args.flash or args.check_package:
        try:
            manifest = verify_release(args.release_dir, require_current=True)
        except (OSError, ValueError, KeyError) as error:
            print("烧录包校验失败：%s\n请先运行 tools/firmware_release.py 构建打包。" % error)
            return 1
        print("烧录包及源码校验通过；编译器：%s；实机验证标记：%s" %
              (manifest["compiler"], manifest["hardware_validated"]))
        if args.check_package:
            return 0
    try:
        import serial
        import serial.tools.list_ports
    except ImportError:
        print("缺少 pyserial，请使用 ESP-IDF 环境，或运行：pip install pyserial")
        return 1

    port = find_port(args.port)
    if not port:
        print("未找到可用串口：请确认开发板 USB 已连接、驱动已安装（CP210x/CH340）")
        return 1
    print("使用串口：%s" % port)

    if args.flash:
        if not do_flash(port, args.release_dir):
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
            collect(s, f, "2. 外设自检 v（未接外设或缺少屏幕资料会报告失败）", 20)
            send(s, "s")
            collect(s, f, "3. 状态查询 s", 2)
            send(s, "p")
            collect(s, f, "4. 模拟放杯 p（正式默认45分钟，演示模式受已保存设置覆盖）", args.wait_seconds)
            send(s, "s")
            collect(s, f, "5. 状态查询 s（是否到时需按实际设定值判断）", 2)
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

    print("\n日志采集完成（不等于全部验收通过）：\n%s" % log_path)
    return 0


if __name__ == "__main__":
    sys.exit(main())
