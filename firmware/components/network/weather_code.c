/*
 * 天气代码映射（network 组件内部模块）
 *
 * WMO 4677 天气代码表（Open-Meteo 使用）：
 *   0 晴；1 基本晴；2 多云；3 阴；45/48 雾；
 *   51-57 毛毛雨；61 小雨 63 中雨 65 大雨 66/67 冻雨；
 *   71 小雪 73 中雪 75 大雪 77 雪粒；
 *   80/81 阵雨 82 强阵雨；85/86 阵雪；95 雷阵雨 96/99 雷阵雨伴冰雹
 */
#include "weather_code.h"

uint8_t weather_wmo_to_icon(uint8_t wmo)
{
    switch (wmo) {
    case 0:            return 0;  /* 晴 */
    case 1:            return 1;  /* 晴间多云 */
    case 2:            return 2;  /* 多云 */
    case 3:            return 3;  /* 阴 */
    case 45:
    case 48:           return 4;  /* 雾 */
    case 51:
    case 53:
    case 55:
    case 56:
    case 57:           return 5;  /* 毛毛雨（含冻毛毛雨） */
    case 61:           return 6;  /* 小雨 */
    case 63:           return 7;  /* 中雨 */
    case 65:           return 8;  /* 大雨 */
    case 66:
    case 67:           return 9;  /* 冻雨 */
    case 71:           return 10; /* 小雪 */
    case 73:           return 11; /* 中雪 */
    case 75:           return 12; /* 大雪 */
    case 77:           return 13; /* 雪粒 */
    case 80:
    case 81:           return 14; /* 阵雨 */
    case 82:           return 15; /* 强阵雨 */
    case 85:
    case 86:           return 16; /* 阵雪 */
    case 95:           return 17; /* 雷阵雨 */
    case 96:
    case 99:           return 18; /* 雷阵雨伴冰雹 */
    default:           return 2;  /* 未知按多云兜底 */
    }
}

const char *weather_wmo_desc(uint8_t wmo)
{
    switch (wmo) {
    case 0:  return "晴";
    case 1:  return "晴间多云";
    case 2:  return "多云";
    case 3:  return "阴";
    case 45:
    case 48: return "雾";
    case 51:
    case 53:
    case 55: return "毛毛雨";
    case 56:
    case 57: return "冻毛毛雨";
    case 61: return "小雨";
    case 63: return "中雨";
    case 65: return "大雨";
    case 66:
    case 67: return "冻雨";
    case 71: return "小雪";
    case 73: return "中雪";
    case 75: return "大雪";
    case 77: return "雪粒";
    case 80:
    case 81: return "阵雨";
    case 82: return "强阵雨";
    case 85:
    case 86: return "阵雪";
    case 95: return "雷阵雨";
    case 96:
    case 99: return "雷阵雨伴冰雹";
    default: return "未知";
    }
}