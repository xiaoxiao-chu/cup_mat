/*
 * 主机端 RAM 盘（storage 服务的平台层替身，测试用）
 *
 * 提供与 diskio_w25q64.c 相同的平台接口：
 *   - storage_platform_init()   分配 8MB RAM 盘（布局与 W25Q64 一致）
 *   - storage_platform_diskio() 返回 RAM 版 diskio 实现
 */
#include <stdlib.h>
#include <string.h>

#include "diskio_impl.h"
#include "esp_err.h"

#define RAM_SECTOR_SIZE  4096u
#define RAM_SECTOR_COUNT 2048u /* 8MB，与实际 W25Q64 一致 */

static uint8_t *s_ram;

esp_err_t storage_platform_init(void)
{
    if (s_ram == NULL) {
        s_ram = (uint8_t *)calloc(RAM_SECTOR_COUNT, RAM_SECTOR_SIZE);
    }
    return (s_ram != NULL) ? ESP_OK : ESP_FAIL;
}

static DSTATUS ram_initialize(BYTE pdrv)
{
    (void)pdrv;
    return (s_ram != NULL) ? 0 : STA_NOINIT;
}

static DSTATUS ram_status(BYTE pdrv)
{
    (void)pdrv;
    return (s_ram != NULL) ? 0 : STA_NOINIT;
}

static DRESULT ram_read(BYTE pdrv, BYTE *buff, uint32_t sector, unsigned count)
{
    (void)pdrv;
    if (s_ram == NULL || sector + count > RAM_SECTOR_COUNT) {
        return RES_PARERR;
    }
    memcpy(buff, s_ram + (size_t)sector * RAM_SECTOR_SIZE, (size_t)count * RAM_SECTOR_SIZE);
    return RES_OK;
}

static DRESULT ram_write(BYTE pdrv, const BYTE *buff, uint32_t sector, unsigned count)
{
    (void)pdrv;
    if (s_ram == NULL || sector + count > RAM_SECTOR_COUNT) {
        return RES_PARERR;
    }
    memcpy(s_ram + (size_t)sector * RAM_SECTOR_SIZE, buff, (size_t)count * RAM_SECTOR_SIZE);
    return RES_OK;
}

static DRESULT ram_ioctl(BYTE pdrv, BYTE cmd, void *buff)
{
    (void)pdrv;
    switch (cmd) {
    case CTRL_SYNC:
        return RES_OK;
    case GET_SECTOR_COUNT:
        *(LBA_t *)buff = RAM_SECTOR_COUNT;
        return RES_OK;
    case GET_SECTOR_SIZE:
        *(WORD *)buff = (WORD)RAM_SECTOR_SIZE;
        return RES_OK;
    case GET_BLOCK_SIZE:
        *(DWORD *)buff = 1;
        return RES_OK;
    default:
        return RES_PARERR;
    }
}

static const ff_diskio_impl_t s_ram_impl = {
    .init   = ram_initialize,
    .status = ram_status,
    .read   = ram_read,
    .write  = ram_write,
    .ioctl  = ram_ioctl,
};

const ff_diskio_impl_t *storage_platform_diskio(void)
{
    return &s_ram_impl;
}

/* ---- 测试辅助 ---- */

/* 全盘填 0xFF（模拟未使用过的 NOR Flash），在 storage_init 之前调用 */
void ram_disk_erase_all(void)
{
    if (s_ram == NULL) {
        storage_platform_init(); /* 确保 RAM 盘已分配 */
    }
    if (s_ram != NULL) {
        memset(s_ram, 0xFF, (size_t)RAM_SECTOR_COUNT * RAM_SECTOR_SIZE);
    }
}

uint8_t *ram_disk_buffer(void)
{
    return s_ram;
}