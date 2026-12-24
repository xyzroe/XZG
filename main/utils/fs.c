#include "fs.h"
#include "xzg_parts.h"
#include "esp_partition.h"

// #define STORAGE_NAMESPACE "nvs_storage"

/* Function to initialize LittleFS for web_data */
esp_err_t mount_storage(const char *base_path)
{
	ESP_LOGI(__func__, "Initializing LittleFS");
	esp_vfs_littlefs_conf_t conf = {
		.base_path = base_path,
		.partition_label = "littlefs",
		.format_if_mount_failed = true,
		.dont_mount = false};

	esp_err_t ret = esp_vfs_littlefs_register(&conf);
	if (ret != ESP_OK)
	{
		if (ret == ESP_FAIL)
		{
			ESP_LOGE(__func__, "Failed to mount or format filesystem");
		}
		else if (ret == ESP_ERR_NOT_FOUND)
		{
			ESP_LOGE(__func__, "Failed to find LittleFS partition");
		}
		else
		{
			ESP_LOGE(__func__, "Failed to initialize LittleFS (%s)", esp_err_to_name(ret));
		}
		return ret;
	}

	size_t total = 0, used = 0;
	ret = esp_littlefs_info(conf.partition_label, &total, &used);
	if (ret != ESP_OK)
	{
		ESP_LOGE(__func__, "Failed to get LittleFS partition information (%s)", esp_err_to_name(ret));
		return ret;
	}

	ESP_LOGI(__func__, "Partition size: total: %dKb, used: %dKb", total / 1024, used / 1024);
	return ESP_OK;
}


void deleteFile(const char *fileName)
{
	if (remove(fileName) != 0)
	{
		ESP_LOGE(__func__, "Error deleting file: %s", fileName);
	}
	else
	{
		ESP_LOGI(__func__, "File deleted successfully: %s", fileName);
	}
}

// Функция для получения информации о файловой системе
void get_fs_info(unsigned int *totalFs, unsigned int *usedFs)
{
	size_t total = 0, used = 0;
	esp_err_t ret = esp_littlefs_info("littlefs", &total, &used);
	if (ret != ESP_OK)
	{
		ESP_LOGE(__func__, "Failed to get LittleFS partition information (%s)", esp_err_to_name(ret));
		*totalFs = 0;
		*usedFs = 0;
	}
	else
	{
		*totalFs = total / 1024; // Преобразование в килобайты
		*usedFs = used / 1024;	 // Преобразование в килобайты
	}
}

// ---- persist ----
static persist_state_t s_persist = PERSIST_MISSING;

persist_state_t persist_state(void) { return s_persist; }
const char *persist_state_str(void) { return s_persist == PERSIST_OK ? "ok" : s_persist == PERSIST_CORRUPT ? "corrupt" : "missing"; }

// blank = both superblock blocks (first 8 KB) read 0xFF: the partition was never written (first use after a USB flash)
static bool part_blank(const esp_partition_t *p)
{
	static uint8_t buf[256];
	for (uint32_t off = 0; off < 2 * p->erase_size && off < p->size; off += sizeof buf)
	{
		if (esp_partition_read(p, off, buf, sizeof buf) != ESP_OK)
			return false;
		for (size_t i = 0; i < sizeof buf; i++)
			if (buf[i] != 0xFF)
				return false;
	}
	return true;
}

esp_err_t mount_persist(void)
{
	const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)XZG_SUB_PERSIST, XZG_PART_PERSIST);
	if (!p)
	{
		s_persist = PERSIST_MISSING;
		ESP_LOGW("persist", "no '%s' partition (subtype 0x%02x): Zigbee data stays on the web FS", XZG_PART_PERSIST, XZG_SUB_PERSIST);
		return ESP_ERR_NOT_FOUND;
	}
	esp_vfs_littlefs_conf_t conf = {
		.base_path = XZG_PERSIST_BASE,
		.partition_label = XZG_PART_PERSIST,
		.format_if_mount_failed = false, // NEVER: a corrupt persist keeps its data for a later look
		.dont_mount = false};
	esp_err_t ret = esp_vfs_littlefs_register(&conf);
	if (ret != ESP_OK && part_blank(p))
	{
		ESP_LOGI("persist", "partition is blank, formatting (first use)");
		conf.format_if_mount_failed = true;
		ret = esp_vfs_littlefs_register(&conf);
	}
	if (ret != ESP_OK)
	{
		s_persist = PERSIST_CORRUPT;
		ESP_LOGE("persist", "mount failed (%s), NOT formatted; Zigbee runs on the web FS until persist is fixed", esp_err_to_name(ret));
		return ret;
	}
	s_persist = PERSIST_OK;
	size_t total = 0, used = 0;
	esp_littlefs_info(XZG_PART_PERSIST, &total, &used);
	ESP_LOGI("persist", "mounted: %u KB, used %u KB", (unsigned)(total / 1024), (unsigned)(used / 1024));
	return ESP_OK;
}

void get_persist_info(unsigned int *totalKb, unsigned int *usedKb)
{
	size_t total = 0, used = 0;
	if (s_persist != PERSIST_OK || esp_littlefs_info(XZG_PART_PERSIST, &total, &used) != ESP_OK)
		total = used = 0;
	*totalKb = total / 1024;
	*usedKb = used / 1024;
}

const char *persist_zb_root(void) { return s_persist == PERSIST_OK ? XZG_PERSIST_BASE "/zb" : XZG_WEBFS_BASE "/zb"; }

static bool fs_info_of(size_t *total, size_t *used)
{
	return esp_littlefs_info(s_persist == PERSIST_OK ? XZG_PART_PERSIST : XZG_PART_WEBFS, total, used) == ESP_OK;
}
size_t persist_free_bytes(void)
{
	size_t t = 0, u = 0;
	return fs_info_of(&t, &u) && t > u ? t - u : 0;
}
size_t persist_total_bytes(void)
{
	size_t t = 0, u = 0;
	return fs_info_of(&t, &u) ? t : 0;
}
