#include "fs.h"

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