
#include "uarts.h"

#define KEEPALIVE_IDLE 10000
#define KEEPALIVE_INTERVAL 30000
#define KEEPALIVE_COUNT 10
#define BUF_SIZE (1024)
#define MAX_CONNECTIONS 5

static int client_1_socks[MAX_CONNECTIONS] = {-1, -1, -1, -1, -1};
static int client_2_socks[MAX_CONNECTIONS] = {-1, -1, -1, -1, -1};

static QueueHandle_t uart_0_queue;
static QueueHandle_t uart_1_queue;
static QueueHandle_t uart_2_queue;

// Helper function for printing UART logs in HEX
static void log_hex(const char *prefix, const uint8_t *data, int len, const char *client_ip)
{
    char hex_str[3 * 128 + 1]; // 3 characters per byte + null terminator
    for (int i = 0; i < len; i++)
    {
        sprintf(hex_str + 3 * i, "%02X ", data[i]);
    }
    hex_str[3 * len] = '\0'; // Null-terminate the string
    if (client_ip && strlen(client_ip) > 0)
    {
        const char *last_segment = strrchr(client_ip, '.');
        if (last_segment)
        {
            last_segment++; // Move past the dot
        }
        else
        {
            last_segment = client_ip; // If no dot found, use the whole IP
        }
        ESP_LOGI(LOG_TAG(), "%s:%s -> %s", prefix, last_segment, hex_str);
    }
    else
    {
        ESP_LOGI(LOG_TAG(), "%s -> %s", prefix, hex_str);
    }
}

static void do_retransmit(const int sock, const char *client_ip, const int uart_num)
{
    int len;
    char rx_buffer[128];

    do
    {
        len = recv(sock, rx_buffer, sizeof(rx_buffer) - 1, 0);
        if (len < 0)
        {
            ESP_LOGE(LOG_TAG(), "Error occurred during receiving: errno %d", errno);
        }
        else if (len == 0)
        {
            ESP_LOGW(LOG_TAG(), "Connection closed");
        }
        else
        {
            rx_buffer[len] = 0; // Null-terminate whatever is received and treat it like a string
            log_hex("S", (uint8_t *)rx_buffer, len, client_ip);

            // Send data to corresponding UART
            uart_write_bytes(uart_num, rx_buffer, len);
        }
    } while (len > 0);
}

typedef struct
{
    int uart_num;
    int port;
    int link;
} uart_task_params_t;

typedef struct
{
    int addr_family;
    uart_task_params_t uart_params;
} tcp_server_params_t;

typedef struct
{
    int sock;
    int uart_num;
} client_handler_params_t;

static void uart_event_task(void *pvParameters)
{
    uart_task_params_t *params = (uart_task_params_t *)pvParameters;
    int uart_num = params->uart_num;
    uart_event_t event;
    uint8_t *dtmp = (uint8_t *)malloc(BUF_SIZE);
    if (dtmp == NULL)
    {
        ESP_LOGE(LOG_TAG(), "Failed to allocate memory for UART buffer");
        vTaskDelete(NULL);
        return;
    }

    QueueHandle_t *uart_queue;
    switch (uart_num)
    {
    case UART_NUM_0:
        uart_queue = &uart_0_queue;
        break;
    case UART_NUM_1:
        uart_queue = &uart_1_queue;
        break;
    case UART_NUM_2:
        uart_queue = &uart_2_queue;
        break;
    default:
        ESP_LOGE(LOG_TAG(), "Invalid UART number: %d", uart_num);
        return;
    }

    for (;;)
    {
        if (xQueueReceive(*uart_queue, (void *)&event, (TickType_t)portMAX_DELAY))
        {
            bzero(dtmp, BUF_SIZE);
            switch (event.type)
            {
            case UART_DATA:
                uart_read_bytes(uart_num, dtmp, event.size, portMAX_DELAY);
                log_hex("U", dtmp, event.size, NULL);

                if (params->link == LAN)
                {
                    // Отправить данные в сокет
                    for (int i = 0; i < MAX_CONNECTIONS; i++)
                    {
                        if (uart_num == UART_NUM_1)
                        {
                            if (client_1_socks[i] != -1)
                            {
                                int to_write = event.size;
                                while (to_write > 0)
                                {
                                    int written = send(client_1_socks[i], dtmp + (event.size - to_write), to_write, 0);
                                    if (written < 0)
                                    {
                                        ESP_LOGE(LOG_TAG(), "Error occurred during sending: errno %d", errno);
                                        break;
                                    }
                                    to_write -= written;
                                }
                            }
                        }
                        else if (uart_num == UART_NUM_2)
                        {
                            if (client_2_socks[i] != -1)
                            {
                                int to_write = event.size;
                                while (to_write > 0)
                                {
                                    int written = send(client_2_socks[i], dtmp + (event.size - to_write), to_write, 0);
                                    if (written < 0)
                                    {
                                        ESP_LOGE(LOG_TAG(), "Error occurred during sending: errno %d", errno);
                                        break;
                                    }
                                    to_write -= written;
                                }
                            }
                        }
                    }
                }
                else if (params->link == USB)
                {
                    uart_write_bytes(UART_NUM_0, dtmp, event.size);
                }
                else if (params->link == UART1)
                {
                    uart_write_bytes(UART_NUM_1, dtmp, event.size);
                }
                else if (params->link == UART2)
                {
                    uart_write_bytes(UART_NUM_2, dtmp, event.size);
                }
                break;
            case UART_FIFO_OVF:
                ESP_LOGI(LOG_TAG(), "hw fifo overflow");
                uart_flush_input(uart_num);
                xQueueReset(*uart_queue);
                break;
            case UART_BUFFER_FULL:
                ESP_LOGI(LOG_TAG(), "ring buffer full");
                uart_flush_input(uart_num);
                xQueueReset(*uart_queue);
                break;
            case UART_PARITY_ERR:
                ESP_LOGI(LOG_TAG(), "uart parity error");
                break;
            case UART_FRAME_ERR:
                ESP_LOGI(LOG_TAG(), "uart frame error");
                break;
            default:
                ESP_LOGI(LOG_TAG(), "uart event type: %d", event.type);
                break;
            }
        }
    }
    free(dtmp);
    vTaskDelete(NULL);
}

static void client_handler_task(void *pvParameters)
{
    client_handler_params_t *params = (client_handler_params_t *)pvParameters;
    int sock = params->sock;
    int uart_num = params->uart_num;

    struct sockaddr_in client_addr;
    socklen_t addr_len = sizeof(client_addr);
    getpeername(sock, (struct sockaddr *)&client_addr, &addr_len);
    char client_ip[INET_ADDRSTRLEN];
    inet_ntoa_r(client_addr.sin_addr, client_ip, sizeof(client_ip));

    do_retransmit(sock, client_ip, uart_num);
    shutdown(sock, 0);
    close(sock);

    // int **client_socks = (uart_num == UART_1_NUM) ? &client_1_socks : &client_2_socks;

    if (uart_num == UART_NUM_1)
    {
        for (int i = 0; i < MAX_CONNECTIONS; i++)
        {
            if (client_1_socks[i] == sock)
            {
                client_1_socks[i] = -1;
                break;
            }
        }
    }
    else
    {
        for (int i = 0; i < MAX_CONNECTIONS; i++)
        {
            if (client_2_socks[i] == sock)
            {
                client_2_socks[i] = -1;
                break;
            }
        }
    }

    free(params);
    vTaskDelete(NULL);
}

static void tcp_server_task(void *pvParameters)
{
    tcp_server_params_t *params = (tcp_server_params_t *)pvParameters;
    int addr_family = params->addr_family;
    int port = params->uart_params.port;
    int uart_num = params->uart_params.uart_num;

    char addr_str[128];
    // int addr_family = AF_INET;
    int ip_protocol = 0;
    int keepAlive = 1;
    int keepIdle = KEEPALIVE_IDLE;
    int keepInterval = KEEPALIVE_INTERVAL;
    int keepCount = KEEPALIVE_COUNT;
    struct sockaddr_in dest_addr; // Используем sockaddr_in для IPv4

    dest_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    dest_addr.sin_family = addr_family; // AF_INET;
    dest_addr.sin_port = htons(port);
    ip_protocol = IPPROTO_IP;

    ESP_LOGW(LOG_TAG(), "Starting TCP server on: %d", port);

    int listen_sock = socket(addr_family, SOCK_STREAM, ip_protocol);
    if (listen_sock < 0)
    {
        ESP_LOGE(LOG_TAG(), "Unable to create socket: errno %d", errno);
        vTaskDelete(NULL);
        return;
    }
    int opt = 1;
    setsockopt(listen_sock, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    ESP_LOGI(LOG_TAG(), "Socket created");

    int err = bind(listen_sock, (struct sockaddr *)&dest_addr, sizeof(dest_addr));
    if (err != 0)
    {
        ESP_LOGE(LOG_TAG(), "Socket unable to bind: errno %d", errno);
        ESP_LOGE(LOG_TAG(), "IPPROTO: %d", addr_family);
        goto CLEAN_UP;
    }
    ESP_LOGI(LOG_TAG(), "Socket bound, port %d", port);

    err = listen(listen_sock, MAX_CONNECTIONS);
    if (err != 0)
    {
        ESP_LOGE(LOG_TAG(), "Error occurred during listen: errno %d", errno);
        goto CLEAN_UP;
    }

    while (1)
    {

        // ESP_LOGI(LOG_TAG(), "Socket listening");

        struct sockaddr_storage source_addr; // Large enough for both IPv4 or IPv6
        socklen_t addr_len = sizeof(source_addr);
        int sock = accept(listen_sock, (struct sockaddr *)&source_addr, &addr_len);
        if (sock < 0)
        {
            ESP_LOGE(LOG_TAG(), "Unable to accept connection: errno %d", errno);
            break;
        }

        // Set tcp keepalive option
        setsockopt(sock, SOL_SOCKET, SO_KEEPALIVE, &keepAlive, sizeof(int));
        setsockopt(sock, IPPROTO_TCP, TCP_KEEPIDLE, &keepIdle, sizeof(int));
        setsockopt(sock, IPPROTO_TCP, TCP_KEEPINTVL, &keepInterval, sizeof(int));
        setsockopt(sock, IPPROTO_TCP, TCP_KEEPCNT, &keepCount, sizeof(int));
        // Convert ip address to string
        inet_ntoa_r(((struct sockaddr_in *)&source_addr)->sin_addr, addr_str, sizeof(addr_str) - 1);

        ESP_LOGI(LOG_TAG(), "Socket accepted ip address: %s", addr_str);

        // Find a slot for the new client
        int slot_found = 0;
        // int **client_socks = (uart_num == UART_1_NUM) ? &client_1_socks : &client_2_socks;

        if (uart_num == UART_NUM_1)
        {
            for (int i = 0; i < MAX_CONNECTIONS; i++)
            {
                if (client_1_socks[i] == -1)
                {
                    client_1_socks[i] = sock;
                    slot_found = 1;
                    break;
                }
            }
        }
        else
        {
            for (int i = 0; i < MAX_CONNECTIONS; i++)
            {
                if (client_2_socks[i] == -1)
                {
                    client_2_socks[i] = sock;
                    slot_found = 1;
                    break;
                }
            }
        }

        if (!slot_found)
        {
            ESP_LOGW(LOG_TAG(), "Max connections reached, closing new connection");
            shutdown(sock, 0);
            close(sock);
        }
        else
        {
            client_handler_params_t *client_params = malloc(sizeof(client_handler_params_t));
            client_params->sock = sock;
            client_params->uart_num = uart_num;

            char client_handler_task_name[15];
            snprintf(client_handler_task_name, sizeof(client_handler_task_name), "clnt_%d", uart_num);

            xTaskCreate(client_handler_task, client_handler_task_name, 4096, client_params, 5, NULL);
        }
    }

CLEAN_UP:
    close(listen_sock);
    vTaskDelete(NULL);
}

typedef struct
{
    int uart_num;
    gpio_num_t tx_pin;
    gpio_num_t rx_pin;
    int baud_rate;
    int data_bits; // UART_DATA_8_BITS;
    int parity;    // UART_PARITY_DISABLE;
    int stop_bits; // UART_STOP_BITS_1;
    int flow_ctrl; // UART_HW_FLOWCTRL_DISABLE;
    gpio_num_t rts_pin;
    gpio_num_t cts_pin;
    int tcp_port;
    uart_link_t uart_link;
} start_uart_proxy_params_t;

void start_uart_proxy(start_uart_proxy_params_t *params)
{
    const uart_config_t uart_config = {
        .baud_rate = params->baud_rate,
        .data_bits = params->data_bits,
        .parity = params->parity,
        .stop_bits = params->stop_bits,
        .flow_ctrl = params->flow_ctrl,
    };

    uart_param_config(params->uart_num, &uart_config);
    uart_set_pin(params->uart_num, params->tx_pin, params->rx_pin, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    uart_driver_install(params->uart_num, BUF_SIZE * 2, BUF_SIZE * 2, 20, (params->uart_num == UART_NUM_1) ? &uart_1_queue : &uart_2_queue, 0);

    uart_task_params_t *uart_params = malloc(sizeof(uart_task_params_t));
    uart_params->uart_num = params->uart_num;
    uart_params->port = params->tcp_port;
    uart_params->link = params->uart_link;

    if (params->uart_link != OFF)
    {
        char uart_task_name[15];
        snprintf(uart_task_name, sizeof(uart_task_name), "uart_%d", params->uart_num);
        xTaskCreate(uart_event_task, uart_task_name, 4096, uart_params, 5, NULL);
    }

    if (params->uart_link == USB)
    {
        uart_task_params_t *usb_params = malloc(sizeof(uart_task_params_t));
        usb_params->uart_num = UART_NUM_0;
        usb_params->port = params->tcp_port;
        if (params->uart_num == UART_NUM_1)
        {
            usb_params->link = UART1;
        }
        else if (params->uart_num == UART_NUM_2)
        {
            usb_params->link = UART2;
        }

        uart_param_config(UART_NUM_0, &uart_config);
        uart_driver_install(UART_NUM_0, BUF_SIZE * 2, BUF_SIZE * 2, 20, &uart_0_queue, 0);
        esp_log_level_set("*", ESP_LOG_NONE);

        xTaskCreate(uart_event_task, "uart_0", 4096, usb_params, 5, NULL);
    }

    if (params->uart_link == LAN)
    {
        tcp_server_params_t *tcp_params = malloc(sizeof(tcp_server_params_t));
        tcp_params->addr_family = AF_INET;
        tcp_params->uart_params = *uart_params;

        char tcp_task_name[15];
        snprintf(tcp_task_name, sizeof(tcp_task_name), "tcp_server_%d", params->uart_num);
        xTaskCreate(tcp_server_task, tcp_task_name, 8192, tcp_params, 5, NULL); // need more stack for tcp server ?
    }
}

void uarts_start(void)
{
    start_uart_proxy_params_t uart_1_params = {
        .uart_num = UART_NUM_1,
        .tx_pin = 17,
        .rx_pin = 5,
        .baud_rate = 115200,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .rts_pin = UART_PIN_NO_CHANGE,
        .cts_pin = UART_PIN_NO_CHANGE,
        .tcp_port = 6638,
        .uart_link = LAN};

    start_uart_proxy(&uart_1_params);

    start_uart_proxy_params_t uart_2_params = {
        .uart_num = UART_NUM_2,
        .tx_pin = 14,
        .rx_pin = 35,
        .baud_rate = 115200,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_CTS_RTS,
        .rts_pin = 36,
        .cts_pin = 12,
        .tcp_port = 6639,
        .uart_link = LAN};

    start_uart_proxy(&uart_2_params);
}