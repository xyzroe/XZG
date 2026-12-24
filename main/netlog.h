#ifndef NETLOG_H
#define NETLOG_H

#include <stdbool.h>
#include "esp_http_server.h"
#include "cJSON.h"

// System log (ESP_LOGx) redirection to the network: UDP, TCP client, HTTP POST, MQTT (existing client)
// and SSE (GET /log-stream on the existing web server). All settings live in logCfg (NVS "logCfg").

void netlog_init(void);   // install the vprintf hook, apply level and start the enabled sinks (call early at boot)
void netlog_apply(void);  // re-apply logCfg at runtime: level, stdout, start/stop/reconfigure sinks (no reboot)
void netlog_stdout_block(bool on); // USB mode: UART0 carries the radio bridge, never write logs to it
esp_err_t netlog_register(httpd_handle_t server); // GET /log-stream
void netlog_summary(int *on, int *bad); // network sinks (UDP/TCP/HTTP/MQTT) running / with an error, for the header icon
cJSON *netlog_status(void); // logStat JSON (caller deletes)

#endif // NETLOG_H
