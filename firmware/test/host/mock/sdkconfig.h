#pragma once
/* Deterministic FatFs host configuration; no firmware build or generated sdkconfig needed. */
#define CONFIG_FATFS_CODEPAGE 437
#define CONFIG_FATFS_LFN_STACK 1
#define CONFIG_FATFS_MAX_LFN 255
#define CONFIG_FATFS_API_ENCODING_UTF_8 1
#define CONFIG_FATFS_VOLUME_COUNT 1
#define CONFIG_WL_SECTOR_SIZE 4096
#define CONFIG_FATFS_PER_FILE_CACHE 1
#define CONFIG_FATFS_DONT_TRUST_FREE_CLUSTER_CNT 0
#define CONFIG_FATFS_DONT_TRUST_LAST_ALLOC 0
#define CONFIG_FATFS_FS_LOCK 8
#define CONFIG_FATFS_TIMEOUT_MS 10000
#define CONFIG_FATFS_USE_DYN_BUFFERS 0

#ifndef MIN
#define MIN(a,b) ((a)<(b)?(a):(b))
#define MAX(a,b) ((a)>(b)?(a):(b))
#endif
