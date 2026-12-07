#!/bin/sh
# 存储服务主机端测试一键脚本（在 firmware 目录下运行）
#
# 用法: sh test/host/run_storage_test.sh [ESP-IDF路径]
# 前置: 本机需先成功执行过一次 idf.py build（生成 build/config/sdkconfig.h）
set -e

cd "$(dirname "$0")/../.."   # 切到 firmware 目录

IDF="${1:-${IDF_PATH:-$HOME/tools/esp-idf-v5.4.5}}"

if [ ! -f build/config/sdkconfig.h ]; then
    echo "缺少 build/config/sdkconfig.h —— 请先在 firmware 目录执行 idf.py build"
    exit 1
fi
if [ ! -f "$IDF/components/fatfs/src/ff.c" ]; then
    echo "找不到 ESP-IDF 源码: $IDF（可作第一个参数传入路径）"
    exit 1
fi

gcc -std=gnu11 -Wall -Wextra -pthread -DNDEBUG -include assert.h \
    -I build/config -I test/host/mock \
    -I components/common/include -I components/storage/include \
    -I "$IDF/components/fatfs/src" -I "$IDF/components/fatfs/diskio" \
    "$IDF/components/fatfs/src/ff.c" "$IDF/components/fatfs/src/ffunicode.c" \
    "$IDF/components/fatfs/diskio/diskio.c" "$IDF/components/fatfs/port/linux/ffsystem.c" \
    components/storage/storage.c components/storage/resource_format.c \
    test/host/ram_diskio.c test/host/storage_test.c \
    -o build_host_storage_test

./build_host_storage_test