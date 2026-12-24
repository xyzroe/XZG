// Host stand-ins for the IDF calls of flash_writer.c and bridge_core.c; behind them: test_bridge_flash.c. run.sh makes one
// forwarding header per IDF header name.
#pragma once
#include <stdio.h>
#include <string.h>
#include "esp_err.h"
#include "esp_partition.h"
#include "esp_image_format.h"
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_NOT_SUPPORTED 0x106
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_INVALID_VERSION 0x10A
#define ESP_ERR_NOT_FINISHED 0x10C
#define IRAM_ATTR
#define DRAM_ATTR
#define RTC_NOINIT_ATTR
#define DRAM_STR(s) s
#define CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ 160
#define REG_WRITE(r, v) ((void)0)   // GPIO12 low
#define esp_cpu_get_cycle_count() 0u
static inline void sim_print(const char *f, uint32_t a, uint32_t b, uint32_t c) { (void)f; (void)a; (void)b; (void)c; }
#define esp_rom_printf sim_print
#define esp_rom_output_tx_wait_idle(n) ((void)(n))
typedef struct { uint16_t revision; uint8_t cores; } esp_chip_info_t;
extern int sim_cores;
static inline void esp_chip_info(esp_chip_info_t *i) { i->revision = 300; i->cores = (uint8_t)sim_cores; }
#define CONFIG_IDF_FIRMWARE_CHIP_ID 0
#define psa_crypto_init() ((void)0)
#define vTaskDelay(t) ((void)(t))

typedef struct { uint32_t size; } esp_flash_t;
extern esp_flash_t *esp_flash_default_chip;
esp_err_t esp_flash_get_physical_size(esp_flash_t *c, uint32_t *n);
esp_err_t esp_flash_read(esp_flash_t *c, void *d, uint32_t a, uint32_t n);
esp_err_t esp_flash_write(esp_flash_t *c, const void *s, uint32_t a, uint32_t n);
esp_err_t esp_flash_erase_region(esp_flash_t *c, uint32_t a, uint32_t n);
const esp_partition_t *esp_ota_get_running_partition(void);

enum { ESP_ROM_SPIFLASH_RESULT_OK = 0 };
int esp_rom_spiflash_erase_sector(uint32_t sec);
int esp_rom_spiflash_write(uint32_t a, const uint32_t *s, int n);
int esp_rom_spiflash_read(uint32_t a, uint32_t *d, int n);
void esp_rom_software_reset_system(void);
typedef struct { uint8_t b[256]; } md5_context_t;   // MD5_CTX of OpenSSL
void esp_rom_md5_init(md5_context_t *c);
void esp_rom_md5_update(md5_context_t *c, const void *d, uint32_t n);
void esp_rom_md5_final(uint8_t out[16], md5_context_t *c);
void spi_flash_disable_interrupts_caches_and_other_cpu(void);
void spi_flash_enable_interrupts_caches_and_other_cpu(void);

#define ESP_IMAGE_HEADER_MAGIC 0xE9
enum { ESP_IMAGE_FLASH_SIZE_4MB = 2, ESP_IMAGE_FLASH_SIZE_8MB, ESP_IMAGE_FLASH_SIZE_16MB };
typedef struct __attribute__((packed)) {
    uint8_t magic, segment_count, spi_mode, spi_speed : 4, spi_size : 4;
    uint32_t entry_addr;
    uint8_t wp_pin, spi_pin_drv[3];
    uint16_t chip_id;
    uint8_t min_chip_rev;
    uint16_t min_chip_rev_full, max_chip_rev_full;
    uint8_t reserved[4], hash_appended;
} esp_image_header_t;

typedef struct { int inst; void *mwdt_dev; } wdt_hal_context_t;
enum { WDT_MWDT0, WDT_MWDT1, WDT_RWDT };
extern int TIMERG0, TIMERG1;
#define RWDT_HAL_CONTEXT_DEFAULT() {.inst = WDT_RWDT}
static inline void wdt_hal_write_protect_disable(wdt_hal_context_t *c) { (void)c; }
static inline void wdt_hal_write_protect_enable(wdt_hal_context_t *c) { (void)c; }
static inline void wdt_hal_feed(wdt_hal_context_t *c) { (void)c; }
static inline void wdt_hal_enable(wdt_hal_context_t *c) { (void)c; }
static inline void wdt_hal_disable(wdt_hal_context_t *c) { (void)c; }
static inline bool wdt_hal_is_enabled(wdt_hal_context_t *c) { (void)c; return true; }

typedef int nvs_handle_t;
enum { NVS_READONLY, NVS_READWRITE };
esp_err_t nvs_open(const char *ns, int mode, nvs_handle_t *h);
void nvs_close(nvs_handle_t h);
esp_err_t nvs_commit(nvs_handle_t h);
esp_err_t nvs_set(nvs_handle_t h, const char *k, const void *d, size_t n);
esp_err_t nvs_get(nvs_handle_t h, const char *k, void *d, size_t *n);
esp_err_t nvs_erase_key(nvs_handle_t h, const char *k);
esp_err_t nvs_erase_all(nvs_handle_t h);
#define nvs_get_blob nvs_get
#define nvs_get_str nvs_get
#define nvs_set_blob nvs_set
static inline esp_err_t nvs_set_str(nvs_handle_t h, const char *k, const char *s) { return nvs_set(h, k, s, strlen(s) + 1); }
static inline esp_err_t nvs_set_u8(nvs_handle_t h, const char *k, uint8_t v) { return nvs_set(h, k, &v, 1); }
static inline esp_err_t nvs_set_u32(nvs_handle_t h, const char *k, uint32_t v) { return nvs_set(h, k, &v, 4); }
static inline esp_err_t nvs_get_u8(nvs_handle_t h, const char *k, uint8_t *v) { size_t n = 1; return nvs_get(h, k, v, &n); }
static inline esp_err_t nvs_get_u32(nvs_handle_t h, const char *k, uint32_t *v) { size_t n = 4; return nvs_get(h, k, v, &n); }
