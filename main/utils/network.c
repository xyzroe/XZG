

#include "network.h"

void print_routing_table()
{
    struct netif *netif = netif_list;
    ESP_LOGI(__func__, "Routing Table:");
    while (netif)
    {
        ESP_LOGI(__func__, "Interface: %c%c%u, IP: " IPSTR ", GW: " IPSTR,
                 netif->name[0], netif->name[1], netif->num,
                 IP2STR(&netif->ip_addr.u_addr.ip4),
                 IP2STR(&netif->gw.u_addr.ip4));
        netif = netif->next;
    }
}