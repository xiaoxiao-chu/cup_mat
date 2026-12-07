/*
 * W25Q64 块设备适配（storage 组件的平台层实现，仅固件编译）
 *
 * 把 bsp_w25q64 驱动包装成 FatFs 的 diskio 接口：
 *   - 扇区 = 4096 字节（与芯片物理扇区一致）；
 *   - 写扇区 = 整扇区擦除 + 16 次页写（FatFs 传入的一定是完整扇区数据）；
 *   - CTRL_TRIM 执行扇区擦除（删除文件时释放空间）。
 */
#include "diskio_impl.h"
#include "ff.h"

#include "bsp_spi_master.h"
#include "bsp_w25q64.h"

#include "esp_log.h"

#define DISK_SECTOR_SIZE  4096u
#define DISK_SECTOR_COUNT (8u * 1024u * 1024u / DISK_SECTOR_SIZE) /* 2048 扇区 */

static DSTATUS w25q_init(BYTE pdrv)
{
    (void)pdrv;
    return (bsp_w25q64_jedec_id() != 0) ? 0 : STA_NOINIT;
}

static DSTATUS w25q_status(BYTE pdrv)
{
    (void)pdrv;
    return (bsp_w25q64_jedec_id() != 0) ? 0 : STA_NOINIT;
}

static DRESULT w25q_read(BYTE pdrv, BYTE *buff, uint32_t sector, unsigned count)
{
    (void)pdrv;
    if (buff == NULL || sector + count > DISK_SECTOR_COUNT) {
        return RES_PARERR;
    }
    esp_err_t err = bsp_w25q64_read(sector * DISK_SECTOR_SIZE, buff,
                                    (size_t)count * DISK_SECTOR_SIZE);
    return (err == ESP_OK) ? RES_OK : RES_ERROR;
}

static DRESULT w25q_write(BYTE pdrv, const BYTE *buff, uint32_t sector, unsigned count)
{
    (void)pdrv;
    if (buff == NULL || sector + count > DISK_SECTOR_COUNT) {
        return RES_PARERR;
    }

    for (unsigned i = 0; i < count; i++, sector++, buff += DISK_SECTOR_SIZE) {
        const uint32_t addr = sector * DISK_SECTOR_SIZE;
        /* 擦除（驱动内部等待完成） */
        if (bsp_w25q64_sector_erase_4k(addr) != ESP_OK) {
            ESP_LOGE("diskio", "扇区 %u 擦除失败", (unsigned)sector);
            return RES_ERROR;
        }
        /* 16 次页写（每页 256 字节，页写接口内部等待完成） */
        for (uint32_t off = 0; off < DISK_SECTOR_SIZE; off += 256) {
            if (bsp_w25q64_page_program(addr + off, buff + off, 256) != ESP_OK) {
                ESP_LOGE("diskio", "扇区 %u 页写失败（偏移 %u）", (unsigned)sector, (unsigned)off);
                return RES_ERROR;
            }
        }
    }
    return RES_OK;
}

static DRESULT w25q_ioctl(BYTE pdrv, BYTE cmd, void *buff)
{
    (void)pdrv;
    switch (cmd) {
    case CTRL_SYNC:
        return (bsp_w25q64_wait_idle(2000) == ESP_OK) ? RES_OK : RES_ERROR;
    case GET_SECTOR_COUNT:
        *(LBA_t *)buff = DISK_SECTOR_COUNT;
        return RES_OK;
    case GET_SECTOR_SIZE:
        *(WORD *)buff = DISK_SECTOR_SIZE;
        return RES_OK;
    case GET_BLOCK_SIZE:
        *(DWORD *)buff = 1; /* 擦除块按扇区数 = 1（4KB） */
        return RES_OK;
    case CTRL_TRIM: {
        /* buff = {首扇区, 末扇区}，执行擦除释放空间 */
        const LBA_t *range = (const LBA_t *)buff;
        for (LBA_t s = range[0]; s <= range[1] && s < DISK_SECTOR_COUNT; s++) {
            if (bsp_w25q64_sector_erase_4k((uint32_t)s * DISK_SECTOR_SIZE) != ESP_OK) {
                return RES_ERROR;
            }
        }
        return RES_OK;
    }
    default:
        return RES_PARERR;
    }
}

static const ff_diskio_impl_t s_w25q64_impl = {
    .init   = w25q_init,
    .status = w25q_status,
    .read   = w25q_read,
    .write  = w25q_write,
    .ioctl  = w25q_ioctl,
};

esp_err_t storage_platform_init(void)
{
    esp_err_t err = bsp_spi_flash_bus_init();
    if (err != ESP_OK) {
        return err;
    }
    return bsp_w25q64_init();
}

const ff_diskio_impl_t *storage_platform_diskio(void)
{
    return &s_w25q64_impl;
}