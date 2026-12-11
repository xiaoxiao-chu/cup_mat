#!/usr/bin/env python3
"""Run the pure firmware tests without flashing. Windows uses MSVC; POSIX uses cc.

python tools/run_host_tests.py [--out PATH] [--idf ESP_IDF_PATH]
Build outputs stay outside the source tree by default.
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
FW = ROOT / "firmware"


def main():
    parser = argparse.ArgumentParser(__doc__)
    parser.add_argument("--out", type=Path, default=Path(tempfile.gettempdir()) / "cupmat-host-tests")
    parser.add_argument("--idf", type=Path, default=Path(os.environ.get("IDF_PATH", "D:/tools/Espressif/Espressif/frameworks/esp-idf-v5.4.5")))
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    windows = os.name == "nt"
    env = os.environ.copy()
    native_clang = Path(os.environ.get("CUPMAT_CLANG", "D:/tools/vivado_re/Vivado/2018.3/win64/tools/clang60_offical/bin/clang.exe"))
    use_mingw_clang = windows and native_clang.is_file()
    if use_mingw_clang:
        cc = str(native_clang)
        env["PATH"] = "D:/tools/Espressif/Espressif/tools/esp-clang/esp-18.1.2_20240912/esp-clang/bin;" + env.get("PATH", "")
    elif windows:
        vc = Path(os.environ.get("CUPMAT_VCVARS", "D:/tools/Visual_Studio_Build_Tools_2022/download/VC/Auxiliary/Build/vcvars64.bat"))
        if vc.is_file():
            result = subprocess.run(["cmd.exe", "/d", "/s", "/c", f'""{vc}" >nul && set"'], capture_output=True)
            for line in result.stdout.decode("mbcs", errors="replace").splitlines():
                if "=" in line and not line.startswith("="):
                    key, value = line.split("=", 1)
                    env[key] = value
        cc = shutil.which("cl.exe", path=env.get("Path", env.get("PATH")))
        if not cc:
            raise SystemExit("MSVC not found; set CUPMAT_VCVARS to vcvars64.bat")
    else:
        cc = os.environ.get("CC", "cc")
    suites = {
        "control": (["common", "control"], ["control/control_logic.c"], "control_logic_test.c"),
        "wav": (["voice"], ["voice/wav_reader.c", "voice/pcm_convert.c"], "wav_reader_test.c"),
        "ble": (["ble"], ["ble/ble_frame.c"], "ble_frame_test.c"),
        "temperature": (["bsp_ds18b20"], ["bsp_ds18b20/ds18b20_convert.c"], "ds18b20_test.c"),
        "light": (["light"], ["light/light_pattern.c"], "light_pattern_test.c"),
        "ui": (["screen"], ["screen/ui_renderer.c"], "ui_renderer_test.c"),
    }
    if (args.idf / "components/json/cJSON/cJSON.c").is_file():
        suites["weather"] = (["network"], ["network/weather_code.c", "network/weather_parse.c"], "weather_test.c")
    fat = args.idf / "components/fatfs"
    if (fat / "src/ff.c").is_file():
        suites["storage"] = (["common", "storage"], ["storage/storage.c", "storage/resource_format.c"], "storage_test.c")
    failed = []
    for name, (components, sources, test) in suites.items():
        target_dir = args.out / name
        target_dir.mkdir(exist_ok=True)
        executable = target_dir / (name + (".exe" if windows else ""))
        includes = [FW / "test/host/mock"] + [FW / "components" / c / "include" for c in components]
        sources = [FW / "components" / c for c in sources] + [FW / "test/host" / test]
        if name == "weather":
            includes.append(args.idf / "components/json/cJSON")
            sources.append(args.idf / "components/json/cJSON/cJSON.c")
        if name == "storage":
            fat_headers = target_dir / "fatfs"
            fat_headers.mkdir(exist_ok=True)
            header = (fat / "src/ff.h").read_text(encoding="utf-8")
            header = header.replace("#if defined(_WIN32)", "#if defined(_MSC_VER)")
            (fat_headers / "ff.h").write_text(header, encoding="utf-8")
            # The copied ff.c includes the adapted header. Its filesystem logic is unchanged.
            for filename in ["ff.c", "ffunicode.c", "diskio.h"]:
                shutil.copy2(fat / "src" / filename, fat_headers / filename)
            for filename in ["diskio.c", "diskio_impl.h"]:
                shutil.copy2(fat / "diskio" / filename, fat_headers / filename)
            shutil.copy2(fat / "port/linux/ffsystem.c", fat_headers / "ffsystem.c")
            if windows:
                disk_source = fat_headers / "diskio.c"
                disk_source.write_text(disk_source.read_text().replace("localtime_r(&t, &tmr);", "localtime_s(&tmr, &t);"))
            includes += [fat_headers, fat / "src", fat / "diskio"]
            sources += [fat_headers / name for name in ["ff.c", "ffunicode.c", "diskio.c", "ffsystem.c"]]
            sources += [FW / "test/host/ram_diskio.c"]
        if windows and not use_mingw_clang:
            command = [cc, "/nologo", "/std:c11", "/utf-8", "/W4", "/D_CRT_SECURE_NO_WARNINGS"]
            command += ["/I" + str(p) for p in includes]
            command += [str(p) for p in sources] + ["/Fe:" + str(executable), "/Fo:" + str(target_dir) + os.sep]
        else:
            command = [cc, "-std=c11", "-Wall", "-Wextra", "-Werror"]
            command += ["-I" + str(p) for p in includes]
            command += [str(p) for p in sources] + ["-o", str(executable), "-lm"]
            if name == "storage":
                command += ["-DNDEBUG", "-include", "assert.h", "-Wno-unused-parameter", "-Wno-unused-variable"]
            if use_mingw_clang:
                command[1:1] = ["--target=x86_64-w64-windows-gnu", "--sysroot=C:/MinGW/mingw64", "-fuse-ld=lld", "-L", "C:/MinGW/mingw64/lib/gcc/x86_64-w64-mingw32/8.1.0"]
        result = subprocess.run(command, cwd=FW, env=env, capture_output=True)
        if result.returncode == 0:
            result = subprocess.run([str(executable)], cwd=FW, env=env, capture_output=True)
        output = result.stdout.decode("utf-8", errors="replace") + result.stderr.decode("utf-8", errors="replace")
        (target_dir / "result.txt").write_text(output, encoding="utf-8")
        print(f"{name}: {'PASS' if result.returncode == 0 else 'FAIL'}")
        if result.returncode:
            print(output[-6000:])
            failed.append(name)
    print("Failed:", ", ".join(failed) or "none")
    return bool(failed)


if __name__ == "__main__":
    sys.exit(main())
