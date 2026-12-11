#!/usr/bin/env python3
"""Offline Kotlin resource-contract check using a locally cached Kotlin compiler.

This does not replace the Android Gradle build. It executes the actual CUP1 serializer
without Android or a phone, exports fixtures, and lets the firmware C validator read them.
"""
import argparse
from pathlib import Path
import os
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]


def main():
    p = argparse.ArgumentParser(__doc__)
    p.add_argument("--cache", type=Path, default=Path("D:/dev/Android/gradle/caches/modules-2/files-2.1"))
    p.add_argument("--out", type=Path, default=Path("D:/Temp/cupmat-android-contract"))
    p.add_argument("--java", default="D:/dev/Java/bin/java.exe")
    args = p.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    jars = [q for q in args.cache.rglob("*.jar") if not q.name.endswith(("-sources.jar", "-javadoc.jar"))]
    compiler = [q for q in jars if "org.jetbrains.kotlin" in str(q) or "trove4j" in str(q) or
                "annotations" in str(q) or "kotlinx-coroutines-core-jvm" in str(q)]
    stdlib = [q for q in jars if q.name.startswith("kotlin-stdlib-")]
    if not compiler or not stdlib:
        raise SystemExit("No local Kotlin compiler/stdlib found; pass --cache or use the Gradle test task")
    cp = os.pathsep.join(str(q) for q in compiler)
    source = ROOT / "app/SmartWaterCoaster/app/src/main/java/com/smartwatercoaster/app"
    target = args.out / "contract.jar"
    command = ["-cp", cp, "org.jetbrains.kotlin.cli.jvm.K2JVMCompiler", "-no-stdlib", "-no-reflect",
               "-jvm-target", "17", "-classpath", os.pathsep.join(str(q) for q in stdlib),
               str(source / "core/model/DeviceModels.kt"), str(source / "media/ResourcePackageCodec.kt"),
               str(ROOT / "tools/ResourceContractCheck.kt"), "-d", str(target)]
    argfile = args.out / "compiler.args"
    argfile.write_text("\n".join('"' + x.replace("\\", "/").replace('"', '\\"') + '"' for x in command), encoding="utf-8")
    result = subprocess.run([args.java, "@" + str(argfile)], cwd=ROOT)
    if result.returncode:
        return result.returncode
    runtime = os.pathsep.join([str(target)] + [str(q) for q in stdlib])
    return subprocess.call([args.java, "-cp", runtime, "ResourceContractCheckKt", str(args.out / "fixtures")], cwd=ROOT)


if __name__ == "__main__":
    sys.exit(main())
