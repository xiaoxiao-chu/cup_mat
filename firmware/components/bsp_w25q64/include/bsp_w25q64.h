/*
 * W25Q64 外部 Flash 驱动（驱动层）
 *
 * 芯片：Winbond W25Q64（8MB / 64Mbit），SPI NOR Flash。
 * 责任：JEDEC ID 探测、读、页写（256B）、4KB 扇区擦除、忙等待、自检。
 * 不负责：文件系统与资源槽位管理（那是 storage 服务的事）。
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 挂载到已初始化的 SPI 总线并探测 JEDEC ID。
 *  @return ESP_OK；总线未初始化返回 ESP_ERR_INVALID_STATE；未探测到芯片返回 ESP_ERR_NOT_FOUND。 */
esp_err_t bsp_w25q64_init(void);

/** @brief 最近一次探测到的 JEDEC ID（0 表示未探测） */
uint32_t bsp_w25q64_jedec_id(void);

/** @brief 读数据（任意长度、任意地址） */
esp_err_t bsp_w25q64_read(uint32_t addr, void *out, size_t len);

/** @brief 页写（len ≤ 256，且不得跨页；调用方负责保证） */
esp_err_t bsp_w25q64_page_program(uint32_t addr, const void *data, size_t len);

/** @brief 擦除 4KB 扇区（addr 需 4KB 对齐） */
esp_err_t bsp_w25q64_sector_erase_4k(uint32_t addr);

/** @brief 等待芯片内部操作（写/擦）完成 */
esp_err_t bsp_w25q64_wait_idle(uint32_t timeout_ms);

/** @brief 自检：在最后一个扇区执行 擦→写→读→比对，结束后再擦干净。
 *  @return ESP_OK 表示通过；芯片未就绪返回 ESP_ERR_INVALID_STATE。 */
esp_err_t bsp_w25q64_selftest(void);

#ifdef __cplusplus
}
#endif