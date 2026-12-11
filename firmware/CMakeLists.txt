# 智能提醒喝水杯垫 —— ESP32 固件工程
# 工具链：ESP-IDF v5.4.x   目标芯片：ESP32（ESP32-WROOM-32E-N8）
cmake_minimum_required(VERSION 3.16)

set(PROJECT_VER "0.6.0")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(cup_mat_fw)
