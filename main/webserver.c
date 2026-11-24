#include "webserver.h"

static httpd_handle_t server = NULL;

static esp_err_t init()
{
    // API handlers
    CHECK(api_init(server));

    // Static file handlers
    //    CHECK(httpd_register_uri_handler(server, &route_get_jquery_js));
    //    CHECK(httpd_register_uri_handler(server, &route_get_styles_css));
    //    CHECK(httpd_register_uri_handler(server, &route_get_index_html));
    //    CHECK(httpd_register_uri_handler(server, &route_get_root));

    return ESP_OK;
}

esp_err_t webserver_start()
{
    if (server)
    {
        ESP_LOGI(__func__, "HTTPD started, trying to stop...");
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

    ESP_LOGI(__func__, "HTTPD started on port %d, free mem: %lu Kb", config.server_port, esp_get_free_heap_size() / 1024);

    return ESP_OK;
}

/*
httpd_handle_t start_webserver(void)
{

    if (server)
    {
        ESP_LOGI(__func__, "HTTPD started, trying to stop...");
        httpd_stop(server);
    }

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.uri_match_fn = httpd_uri_match_wildcard;
    config.max_uri_handlers = 100;
    config.stack_size = 32768;
    config.lru_purge_enable = true;
    config.max_open_sockets = 10;
    config.send_wait_timeout = 3;
    config.recv_wait_timeout = 5;

    if (httpd_start(&server, &config) == ESP_OK)
    {
        if (httpd_register_uri_handler(server, &hello) != ESP_OK)
        {
            ESP_LOGE(__func__, "Failed to register /hello URI handler");
        }

        if (httpd_register_uri_handler(server, &file) != ESP_OK)
        {
            ESP_LOGE(__func__, "Failed to register / URI handler");
        }

        file_download.user_ctx = server_data;

        if (httpd_register_uri_handler(server, &file_download))
        {
            ESP_LOGE(__func__, "Failed to register / URI handler");
        }
    }
    else
    {
        ESP_LOGE(__func__, "Failed to start web server");
        return NULL;
    }
    return server;
}
*/