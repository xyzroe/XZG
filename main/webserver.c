#include "webserver.h"

static httpd_handle_t server = NULL;

static esp_err_t init()
{
    // API handlers
    CHECK(api_init(server));

    return ESP_OK;
}

esp_err_t webserver_start()
{
    if (server)
    {
        ESP_LOGI(__func__, "restarting httpd");
        httpd_stop(server);
    }

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.uri_match_fn = httpd_uri_match_wildcard;
    config.max_uri_handlers = 100;
    config.stack_size = HTTPD_STACK_SIZE;
    config.lru_purge_enable = true;
    config.max_open_sockets = 10;
    config.send_wait_timeout = 3;
    config.recv_wait_timeout = 5;

    CHECK(httpd_start(&server, &config));
    CHECK(init());

    ESP_LOGI(__func__, "httpd on :%d, heap %luK", config.server_port, esp_get_free_heap_size() / 1024);

    return ESP_OK;
}
