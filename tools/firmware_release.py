#!/usr/bin/env python3
"""Build the configured main firmware, then package images with source/file hashes.

Run in an activated ESP-IDF environment. This command never flashes a device.
  python tools/firmware_release.py --build-dir firmware/build
  python tools/firmware_release.py --verify firmware/build/release --require-current
"""
import argparse
from datetime import datetime, timezone
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
FIRMWARE = ROOT / "firmware"
IMAGES = {"0x1000": "bootloader.bin", "0x8000": "partition-table.bin", "0x10000": "cup_mat_fw.bin"}


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def source_snapshot():
    files = [FIRMWARE / name for name in ("CMakeLists.txt", "sdkconfig.defaults", "partitions.csv")]
    for directory in ("main", "components"):
        files.extend(p for p in (FIRMWARE / directory).rglob("*") if p.is_file()
                     and "__pycache__" not in p.parts)
    return {p.relative_to(FIRMWARE).as_posix(): sha256(p) for p in sorted(files)}


def snapshot_hash(snapshot):
    return hashlib.sha256(json.dumps(snapshot, sort_keys=True).encode()).hexdigest()


def verify_release(directory, require_current=False):
    directory = Path(directory).resolve()
    manifest = json.loads((directory / "manifest.json").read_text(encoding="utf-8"))
    if manifest.get("schema") != 1 or manifest.get("project_name") != "cup_mat_fw" or manifest.get("target") != "esp32":
        raise ValueError("不是杯垫 ESP32 主固件烧录包")
    assets = manifest["assets"]
    if len(assets) != len(IMAGES) or {a["offset"]: a["file"] for a in assets} != IMAGES:
        raise ValueError("烧录包地址或文件清单不完整")
    settings = manifest["flash_settings"]
    if settings.get("flash_mode") not in {"dio", "dout", "qio", "qout"} or settings.get("flash_freq") not in {"20m", "26m", "40m", "80m"} or settings.get("flash_size") not in {"4MB", "8MB"}:
        raise ValueError("烧录参数不受支持")
    flash_bytes = int(settings["flash_size"][:-2]) * 1024 * 1024
    ordered = sorted(assets, key=lambda a: int(a["offset"], 16))
    for index, asset in enumerate(ordered):
        path = directory / asset["file"]
        if path.stat().st_size != asset["size_bytes"] or sha256(path) != asset["sha256"]:
            raise ValueError("固件文件校验失败：" + asset["file"])
        end = int(asset["offset"], 16) + asset["size_bytes"]
        limit = int(ordered[index + 1]["offset"], 16) if index + 1 < len(ordered) else flash_bytes
        if end > limit:
            raise ValueError("固件文件超出烧录区域：" + asset["file"])
    if sha256(directory / "sdkconfig.build") != manifest["sdkconfig_sha256"]:
        raise ValueError("构建配置校验失败")
    recorded = manifest["source_sha256"]
    if snapshot_hash(recorded) != manifest["source_snapshot_sha256"]:
        raise ValueError("源码清单校验失败")
    if require_current and recorded != source_snapshot():
        raise ValueError("烧录包对应的源码与当前主工程不同，请重新构建打包")
    return manifest


def build_release(build_dir, output, cmake, jobs):
    build_dir = build_dir.resolve()
    output = output.resolve()
    # Keep build outputs separate from the package; never overwrite an unrelated directory.
    if output.exists() and any(output.iterdir()):
        raise ValueError("输出目录已有文件，请使用新的 --out 目录")
    desc = json.loads((build_dir / "project_description.json").read_text(encoding="utf-8"))
    if Path(desc["project_path"]).resolve() != FIRMWARE.resolve() or desc["project_name"] != "cup_mat_fw":
        raise ValueError("构建目录不是当前 firmware/ 主工程，请先重新配置")
    before = source_snapshot()
    config = Path(desc["config_file"])
    config_before = sha256(config)
    subprocess.run([cmake, "--build", str(build_dir), "--parallel", str(jobs)], check=True)
    if before != source_snapshot() or config_before != sha256(config):
        raise ValueError("构建过程中源码或配置发生变化，请重新运行")
    desc = json.loads((build_dir / "project_description.json").read_text(encoding="utf-8"))
    flash = json.loads((build_dir / "flasher_args.json").read_text(encoding="utf-8"))
    if set(flash["flash_files"]) != set(IMAGES):
        raise ValueError("构建产物的分区地址与 ESP32 主工程不符")
    compiler = desc["c_compiler"]
    compiler_version = subprocess.check_output([compiler, "--version"], text=True, encoding="utf-8").splitlines()[0]
    compiler_kind = "clang" if "clang" in Path(compiler).name.lower() else "gcc"
    output.parent.mkdir(parents=True, exist_ok=True)
    # Stage and verify the entire package before exposing it at the destination.
    with tempfile.TemporaryDirectory(prefix="cupmat-package-", dir=output.parent) as temp:
        staging = Path(temp)
        assets = []
        for offset, name in IMAGES.items():
            shutil.copy2(build_dir / flash["flash_files"][offset], staging / name)
            assets.append({"offset": offset, "file": name, "size_bytes": (staging / name).stat().st_size,
                           "sha256": sha256(staging / name)})
        shutil.copy2(config, staging / "sdkconfig.build")
        version_header = (Path(desc["idf_path"]) / "components/esp_common/include/esp_idf_version.h").read_text(encoding="utf-8")
        idf_version = ".".join(re.search(r"#define ESP_IDF_VERSION_" + part + r"\s+(\d+)", version_header).group(1)
                               for part in ("MAJOR", "MINOR", "PATCH"))
        manifest = {"schema": 1, "project_name": "cup_mat_fw", "project_version": desc["project_version"],
                    "created_at": datetime.now(timezone.utc).isoformat(), "target": desc["target"],
                    "compiler": compiler_kind, "compiler_version": compiler_version,
                    "idf_version": idf_version,
                    "hardware_validated": False, "flash_settings": flash["flash_settings"], "assets": assets,
                    "sdkconfig_sha256": sha256(staging / "sdkconfig.build"),
                    "source_snapshot_sha256": snapshot_hash(before), "source_sha256": before}
        (staging / "manifest.json").write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        verify_release(staging, require_current=True)
        output.mkdir(exist_ok=True)
        for path in staging.iterdir():
            shutil.copy2(path, output / path.name)
    verify_release(output, require_current=True)
    print("烧录包已生成并校验：", output)
    print("编译器：", compiler_version)
    print("实机验证：尚未执行；本命令没有烧录设备")


def main():
    parser = argparse.ArgumentParser(__doc__)
    parser.add_argument("--build-dir", type=Path, default=FIRMWARE / "build")
    parser.add_argument("--out", type=Path, default=FIRMWARE / "build/release")
    parser.add_argument("--cmake", default="cmake")
    parser.add_argument("--jobs", type=int, default=6)
    parser.add_argument("--verify", type=Path)
    parser.add_argument("--require-current", action="store_true")
    args = parser.parse_args()
    try:
        if args.verify:
            manifest = verify_release(args.verify, args.require_current)
            print("烧录包校验通过；编译器：", manifest["compiler"], "；实机验证：", manifest["hardware_validated"])
        else:
            build_release(args.build_dir, args.out, args.cmake, args.jobs)
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as error:
        print("失败：", error, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
