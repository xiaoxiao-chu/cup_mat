#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
生成固件内置演示提示音（22.05kHz / 16bit / 单声道 WAV）

产物（components/voice/sounds/）：
  boot.wav  开机"叮"：880Hz 单音，指数衰减
  beep.wav  放杯"嘀"：1200Hz 短音
  bell.wav  到时"叮咚"：E6(1318.5Hz) -> B5(987.8Hz) 双音

说明：正式版语音从外部 Flash 的资源文件播放（格式见《资源格式与槽位表》），
      这里的嵌入式音效仅用于硬件未接外部 Flash 阶段的演示与联调。
用法：python gen_demo_sounds.py
"""
import math
import pathlib
import struct
import wave

SR = 22050
PEAK = 0.72


def tone(freq, dur, tau):
    """单音：正弦 + 指数衰减包络 + 首尾微淡入淡出（防爆音）"""
    n = int(SR * dur)
    out = []
    for i in range(n):
        t = i / SR
        env = math.exp(-t / tau)
        att = min(1.0, t / 0.004)            # 4ms 淡入
        rel = min(1.0, (dur - t) / 0.008)    # 8ms 淡出
        env *= min(att, rel)
        out.append(int(32767 * PEAK * env * math.sin(2 * math.pi * freq * t)))
    return out


def write_wav(path, samples):
    with wave.open(str(path), "wb") as f:
        f.setnchannels(1)
        f.setsampwidth(2)
        f.setframerate(SR)
        f.writeframes(struct.pack("<%dh" % len(samples), *samples))


def main():
    out_dir = pathlib.Path(__file__).resolve().parent.parent / "sounds"
    out_dir.mkdir(parents=True, exist_ok=True)

    write_wav(out_dir / "boot.wav", tone(880.0, 0.35, 0.15))
    write_wav(out_dir / "beep.wav", tone(1200.0, 0.09, 0.08))
    write_wav(out_dir / "bell.wav", tone(1318.5, 0.18, 0.12) + tone(987.8, 0.55, 0.30))

    for name in ("boot.wav", "beep.wav", "bell.wav"):
        p = out_dir / name
        print(f"{name}: {p.stat().st_size} 字节")


if __name__ == "__main__":
    main()