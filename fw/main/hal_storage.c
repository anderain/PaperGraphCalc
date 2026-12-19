/*
 * hal_storage — SD-card file storage for the M5Stack PaperS3.
 *
 * The PaperS3 microSD slot is wired to SPI2 (CLK 39, MOSI 38, MISO 40,
 * CS 47).  The e-paper panel uses the I80 parallel bus and the touch
 * controller uses I2C1, so there is no pin conflict.
 *
 * Mounting is lazy and non-fatal: if no card is present the read/write
 * calls return HAL_STORAGE_NO_MEDIA and the application keeps running.
 * A failed mount frees the SPI bus so a later write can retry after the
 * user inserts a card.
 */

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "hal.h"

#include "driver/gpio.h"
#include "driver/sdspi_host.h"
#include "driver/spi_common.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"

static const char *TAG = "hal-storage";

#define SD_MOUNT_POINT "/sdcard"

#define SD_PIN_CLK   39
#define SD_PIN_MOSI  38
#define SD_PIN_MISO  40
#define SD_PIN_CS    47

static sdmmc_card_t *s_card;
static bool          s_mounted;
static bool          s_bus_ready;
static bool          s_mount_warned;

static bool storage_mount(void)
{
    if (s_mounted) {
        return true;
    }

    esp_err_t err;
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();

    host.slot = SPI2_HOST;
    slot.host_id = host.slot;
    slot.gpio_cs = SD_PIN_CS;

    if (!s_bus_ready) {
        spi_bus_config_t bus = {
            .mosi_io_num = SD_PIN_MOSI,
            .miso_io_num = SD_PIN_MISO,
            .sclk_io_num = SD_PIN_CLK,
            .quadwp_io_num = -1,
            .quadhd_io_num = -1,
            .max_transfer_sz = 4000,
        };

        gpio_set_pull_mode((gpio_num_t)SD_PIN_MOSI, GPIO_PULLUP_ONLY);
        gpio_set_pull_mode((gpio_num_t)SD_PIN_MISO, GPIO_PULLUP_ONLY);
        gpio_set_pull_mode((gpio_num_t)SD_PIN_CLK, GPIO_PULLUP_ONLY);
        gpio_set_pull_mode((gpio_num_t)SD_PIN_CS, GPIO_PULLUP_ONLY);

        err = spi_bus_initialize(host.slot, &bus, SDSPI_DEFAULT_DMA);
        if (err != ESP_OK) {
            if (!s_mount_warned) {
                ESP_LOGW(TAG, "SPI bus init failed: %s",
                         esp_err_to_name(err));
                s_mount_warned = true;
            }
            return false;
        }
        s_bus_ready = true;
    }

    esp_vfs_fat_sdmmc_mount_config_t mount_cfg = {
        .format_if_mount_failed = false,
        .max_files = 2,
        .allocation_unit_size = 16 * 1024,
        .disk_status_check_enable = false,
        .use_one_fat = false,
    };

    err = esp_vfs_fat_sdspi_mount(SD_MOUNT_POINT, &host, &slot, &mount_cfg,
                                  &s_card);
    if (err != ESP_OK) {
        if (!s_mount_warned) {
            ESP_LOGW(TAG, "SD mount failed: %s", esp_err_to_name(err));
            s_mount_warned = true;
        }
        spi_bus_free(host.slot);
        s_bus_ready = false;
        return false;
    }

    s_mounted = true;
    s_mount_warned = false;
    ESP_LOGI(TAG, "SD card mounted on %s", SD_MOUNT_POINT);
    return true;
}

static bool storage_path(const char *name, char *out, size_t cap)
{
    const int n = snprintf(out, cap, "%s/%s", SD_MOUNT_POINT, name);

    return n > 0 && (size_t)n < cap;
}

hal_storage_result_t hal_storage_read(const char *name, char *buf,
                                      size_t cap, size_t *out_len)
{
    char path[128];
    FILE *f;
    long size;
    size_t rd;

    if (buf == NULL || cap == 0 || name == NULL) {
        return HAL_STORAGE_IO_ERROR;
    }
    if (!storage_path(name, path, sizeof(path))) {
        return HAL_STORAGE_IO_ERROR;
    }
    if (!storage_mount()) {
        return HAL_STORAGE_NO_MEDIA;
    }

    f = fopen(path, "rb");
    if (f == NULL) {
        return (errno == ENOENT) ? HAL_STORAGE_NOT_FOUND
                                 : HAL_STORAGE_IO_ERROR;
    }

    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return HAL_STORAGE_IO_ERROR;
    }
    size = ftell(f);
    if (size < 0) {
        fclose(f);
        return HAL_STORAGE_IO_ERROR;
    }
    if ((size_t)size >= cap) {
        fclose(f);
        return HAL_STORAGE_TOO_LARGE;
    }
    rewind(f);

    rd = fread(buf, 1, (size_t)size, f);
    if (fclose(f) != 0 || rd != (size_t)size) {
        return HAL_STORAGE_IO_ERROR;
    }

    buf[rd] = '\0';
    if (out_len != NULL) {
        *out_len = rd;
    }
    return HAL_STORAGE_OK;
}

hal_storage_result_t hal_storage_write(const char *name, const char *buf,
                                       size_t len)
{
    char path[128];
    FILE *f;
    size_t wr;

    if (buf == NULL || name == NULL) {
        return HAL_STORAGE_IO_ERROR;
    }
    if (!storage_path(name, path, sizeof(path))) {
        return HAL_STORAGE_IO_ERROR;
    }
    if (!storage_mount()) {
        return HAL_STORAGE_NO_MEDIA;
    }

    f = fopen(path, "wb");
    if (f == NULL) {
        return HAL_STORAGE_IO_ERROR;
    }

    wr = fwrite(buf, 1, len, f);
    if (fclose(f) != 0 || wr != len) {
        return HAL_STORAGE_IO_ERROR;
    }
    return HAL_STORAGE_OK;
}

hal_storage_result_t hal_storage_remove(const char *name)
{
    char path[128];

    if (name == NULL || !storage_path(name, path, sizeof(path))) {
        return HAL_STORAGE_IO_ERROR;
    }
    if (!storage_mount()) {
        return HAL_STORAGE_NO_MEDIA;
    }

    if (remove(path) != 0) {
        return (errno == ENOENT) ? HAL_STORAGE_NOT_FOUND
                                 : HAL_STORAGE_IO_ERROR;
    }
    return HAL_STORAGE_OK;
}

static bool name_has_ext_ci(const char *name, const char *ext)
{
    const size_t n = strlen(name);
    const size_t e = strlen(ext);

    if (e == 0 || n < e) {
        return false;
    }
    for (size_t i = 0; i < e; i++) {
        char a = name[n - e + i];
        char b = ext[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) {
            return false;
        }
    }
    return true;
}

hal_storage_result_t hal_storage_list(const char *ext,
                                      char names[][HAL_STORAGE_NAME_MAX],
                                      int max, int *out_count)
{
    DIR *dir;
    struct dirent *de;
    int count = 0;

    if (out_count != NULL) {
        *out_count = 0;
    }
    if (ext == NULL || names == NULL || max <= 0) {
        return HAL_STORAGE_IO_ERROR;
    }
    if (!storage_mount()) {
        return HAL_STORAGE_NO_MEDIA;
    }

    dir = opendir(SD_MOUNT_POINT);
    if (dir == NULL) {
        return HAL_STORAGE_IO_ERROR;
    }
    while (count < max && (de = readdir(dir)) != NULL) {
        const char *name = de->d_name;
        if (name[0] == '.') {
            continue;
        }
        if (de->d_type != DT_UNKNOWN && de->d_type != DT_REG) {
            continue;
        }
        if (!name_has_ext_ci(name, ext)) {
            continue;
        }
        if (strlen(name) >= HAL_STORAGE_NAME_MAX) {
            continue;
        }
        strcpy(names[count], name);
        count++;
    }
    closedir(dir);

    if (out_count != NULL) {
        *out_count = count;
    }
    return HAL_STORAGE_OK;
}
