#ifndef CONFIG_H
#define CONFIG_H

#include "utils/common.h"
#include "utils/json.h"
#include "utils/logic.h"

#define DEBOUNCE_TIME 70
#define MAX_DEV_ID_LONG 50

#define ZB_TCP_PORT 6638 // any port ever. later setup from config file
#define ZB_SERIAL_SPEED 115200
#define NTP_TIME_ZONE "Europe/Berlin"
#define NTP_SERV_1 "pool.ntp.org"
#define NTP_SERV_2 "time.google.com"
#define DNS_SERV_1 "1.1.1.1"
#define DNS_SERV_2 "8.8.8.8"
#define NETWORK_MASK "255.255.255.0"
#define NETWORK_ZERO "0.0.0.0"
#define NM_START_TIME "23:00"
#define NM_END_TIME "07:00"
#define UPD_CHK_TIME "01:00"
#define UPD_CHK_DAY "*"

#define MAX_SOCKET_CLIENTS 5

#define FORMAT_LITTLEFS_IF_FAILED true

#define BUFFER_SIZE 256

// CC2652 settings (FOR BSL VALIDATION!)
#define NEED_BSL_PIN 15  // CC2652 pin number (FOR BSL VALIDATION!)
#define NEED_BSL_LEVEL 1 // 0-ERROR 1-LOW 2-HIGH

// const int16_t overseerInterval = 5; // check lan or wifi connection every 5sec
// const uint8_t overseerMaxRetry = 3; // 5x12 = 60sec delay for AP start

/*
typedef enum
{
  WORK_MODE_NETWORK,
  WORK_MODE_USB
} WORK_MODE_t;
*/

typedef enum
{
  OFF,
  LAN,
  USB,
  UART1,
  UART2
} uart_link_t;

// Radio role of a UART port (hw config key "role"). 0/1 keep the values of the old GENERIC /
// CC_ZB_COORDINATOR; anything unknown is read back as RAW (board.c).
typedef enum
{
  UART_ROLE_RAW = 0,    // plain bridge, no firmware-side radio traffic
  UART_ROLE_ZSTACK = 1, // TI Z-Stack ZNP (MT protocol)
  UART_ROLE_EZSP = 2,   // Silabs EmberZNet NCP (ASH + EZSP)
  UART_ROLE_MAX
} uart_role_t;

typedef enum
{
  ETH_PHY_NONE = -1,
  ETH_PHY_LAN8720,
  ETH_PHY_TLK110, // no IDF driver, handled as generic 802.3 PHY
  ETH_PHY_DP83848,
  ETH_PHY_IP101,
  ETH_PHY_RTL8201,
  ETH_PHY_KSZ80XX,
  ETH_PHY_GENERIC,
  ETH_PHY_MAX
} eth_type_t;

// Board detection / hardware config state
typedef enum
{
  HW_UNKNOWN = 0, // never detected (fresh NVS) -> run autodetect
  HW_AUTO,        // exactly one board matched, applied
  HW_CONFIRM,     // several boards matched, first applied, user must confirm
  HW_MANUAL,      // nothing matched, user must set pins
  HW_USER         // set or confirmed by the user
} hw_status_t;

typedef enum
{
  ETH_CLOCK_GPIO0_IN,
  ETH_CLOCK_GPIO0_OUT,
  ETH_CLOCK_GPIO16_OUT,
  ETH_CLOCK_GPIO17_OUT
} eth_clock_mode_t;

typedef enum
{
  POWER_LED,
  MODE_LED,
  ZB_LED
} LED_t;

typedef enum
{
  UNDEFINED,
  COORDINATOR,
  ROUTER,
  OPENTHREAD
} ZB_ROLE_t;


typedef struct
{
  char name[15]; // = "";
  uint8_t pin;   // = -1;
  LEDMode mode;
  bool active;
} LEDSettings;

typedef struct
{
  LEDSettings modeLED;
  LEDSettings powerLED;
} LEDControl;

/*
typedef enum
{
  XZG,
  ZIGBEE
} usbMode;
*/
typedef enum
{
  UPD_ESP,
  UPD_ZB
} updInfoType;

// Ethernet settings structure
typedef struct
{
  int8_t addr; // -1 = auto
  gpio_num_t pwrPin;
  gpio_num_t mdcPin;
  gpio_num_t mdiPin;
  eth_type_t phyType;
  eth_clock_mode_t clkMode;
  // int pwrAltPin;
} EthConfig;

// UART settings structure
typedef struct
{
  gpio_num_t txPin;
  gpio_num_t rxPin;
  gpio_num_t rstPin;
  gpio_num_t bslPin;

  uint8_t baudRate; // 9600 * baudRate
  uint8_t dataBits;
  uint8_t parity;
  uint8_t stopBits;
  uint8_t flowCtrl;
  gpio_num_t rtsPin;
  gpio_num_t ctsPin;
  uint16_t tcpPort;
  uart_link_t uartLink;
  uart_role_t uartRole;

} UartConfig;

// Miscellaneous settings structure
typedef struct
{
  gpio_num_t btnPin;
  uint8_t btnPlr;
  gpio_num_t uartSelPin;
  uint8_t uartSelPlr;
  gpio_num_t ledModePin;
  uint8_t ledModePlr;
  gpio_num_t ledPwrPin;
  uint8_t ledPwrPlr;
  gpio_num_t oneWirePin;
} MistConfig;

typedef struct
{
  char board[50];
  char vendor[32];
  char logo[96]; // file in LittleFS or URL, empty = default
  char css[96];  // file in LittleFS or URL, empty = default
  hw_status_t status;
  uint8_t tempOffset;
  EthConfig eth;
  UartConfig uart1;
  UartConfig uart2;
  MistConfig mist;
} ThisConfigStruct;

typedef struct
{
  bool hwBtnIs;    // = false;
  bool hwLedUsbIs; // = false;
  bool hwLedPwrIs; // = false;
  // bool hwUartSelIs = false;
  bool hwZigbeeIs; // = false;
  bool oneWireIs;  // = false;

  bool connectedSocket[MAX_SOCKET_CLIENTS]; //[10]
  uint8_t connectedClients;
  unsigned long socketTime;

  bool connectedEther; // = false;
  bool ethIPv6;        // = false;

  bool connectedWifi; // = false;
  bool wifiIPv6;      // = false;

  bool apStarted;              // = false;
  bool wifiWebSetupInProgress; // = false;

  bool vpnWgInit;    // = false;
  bool vpnWgConnect; // = false;
  ip4_addr_t vpnWgPeerIp;
  unsigned long vpnWgCheckTime;

  bool vpnHnInit; // = false;
  bool mqttConn;  // = false;
  unsigned long mqttReconnectTime;
  unsigned long mqttHeartbeatTime;

  bool disableLeds;
  // bool zbLedState;
  bool zbFlashing;


  bool updateEspAvail;
  bool updateZbAvail;

  char lastESPVer[20];
  char lastZBVer[20];
  // ip4_addr_t savedWifiDNS;
  // ip4_addr_t savedEthDNS;

  bool firstUpdCheck; // = false;

  uint32_t last1wAsk; // = 0;
  float temp1w;       // = 0;

  bool needFsDownload; // = false;

  char ethMac[20];
  uint8_t ethSpeed;

  char wifiMac[20];
  uint8_t wifiSpeed;

} SysVarsStruct;

// Network configuration structure
#define AP_MODE_FALLBACK 0
#define AP_MODE_ALWAYS 1
#define AP_MODE_BRIDGE 2

typedef struct
{
  // Wi-Fi
  bool wifiEnable;
  // int wifiPower;
  // wifi_power_t wifiPower;
  // wifi_mode_t wifiMode;
  // uint8_t wifiMode;
  char wifiSsid[50];
  char wifiPass[80];
  bool wifiDhcp;
  ip4_addr_t wifiIp;
  ip4_addr_t wifiMask;
  ip4_addr_t wifiGate;
  ip4_addr_t wifiDns1;
  ip4_addr_t wifiDns2;
  // Access point: 0 = only as a fallback, 1 = always on (own network), 2 = always on, bridged to Ethernet
  uint8_t apMode;
  char apSsid[33]; // empty = device id
  char apPass[64]; // empty = open, otherwise WPA2 (8+ chars)
  uint8_t apChannel;
  // LAN
  bool ethEnable;
  bool ethDhcp;
  ip4_addr_t ethIp;
  ip4_addr_t ethMask;
  ip4_addr_t ethGate;
  ip4_addr_t ethDns1;
  ip4_addr_t ethDns2;

  char ntpServ1[50];
  char ntpServ2[50];

  bool disableWeb; // when socket connected
  bool webAuth;
  char webUser[50];
  char webPass[50];

  bool fwEnabled;    // firewall for socket connection
  ip4_addr_t fwIp;   // allowed IP base
  ip4_addr_t fwMask; // allowed mask

} NetworkConfigStruct;

// VPN configuration structure
typedef struct
{
  // Wireguard
  bool wgEnable;
  ip4_addr_t wgLocalIP;
  ip4_addr_t wgLocalSubnet;
  uint16_t wgLocalPort;
  ip4_addr_t wgLocalGateway;
  char wgLocalPrivKey[50];
  char wgEndAddr[50];
  char wgEndPubKey[50];
  uint16_t wgEndPort;
  ip4_addr_t wgAllowedIP;
  ip4_addr_t wgAllowedMask;
  bool wgMakeDefault;
  char wgPreSharedKey[50];
  uint16_t wgKeepalive; // PersistentKeepalive seconds, 0 = off

} VpnConfigStruct;

// MQTT configuration structure
typedef struct
{
  bool enable;
  char server[60];
  uint16_t port;
  char user[30];
  char pass[50];
  char topic[50];
  // bool retain; // commented as per the structure definition
  uint16_t updateInt;
  bool discovery; // Home Assistant MQTT discovery, published once per boot
  bool homed;
  char haPrefix[24];
  char homedPrefix[24];     // HOMEd Custom: register the device with bindings via command/custom
  uint16_t reconnectInt;
  // unsigned long heartbeatTime;
} MqttConfigStruct;

// Network log sinks (netlog.c), NVS key "logCfg"
typedef struct
{
  bool stdoutEn;   // keep writing logs to the UART0 console
  uint8_t level;   // 0 none .. 5 verbose, esp_log_level_set("*")
  bool udpEn;
  char udpHost[64];
  uint16_t udpPort;
  bool tcpEn;
  char tcpHost[64];
  uint16_t tcpPort;
  bool httpEn;
  char httpUrl[128];
  bool mqttEn;
  char mqttTopic[64]; // empty = <mqtt topic>/log
  bool sseEn;
} LogConfigStruct;

// System configuration structure
typedef struct
{
  // bool keepWeb; // when usb mode active

  // uint32_t serialSpeed;
  // uint16_t socketPort;

  bool disableLedUSB;
  bool disableLedPwr;

  uint16_t refreshLogs;

  char timeZone[50];
  // char ntpServ1[50];
  // char ntpServ2[50];

  bool nmEnable;
  char nmStart[6];
  char nmEnd[6];

  // WORK_MODE_t prevWorkMode; // for button // WORK_MODE_t
  uint8_t workMode; // 0 = network (TCP bridge), 1 = USB bridge

  // ZB_ROLE_t zbRole;
  // char zbFw[30];

  char updCheckTime[6];
  char updCheckDay[3];
  bool updAutoInst;
  // Device ID: name of the device everywhere (mDNS, DHCP, AP, MQTT, HA, ...). Empty = XZG-XXXX from the MAC at boot
  char deviceId[MAX_DEV_ID_LONG];
} SystemConfigStruct;

// Function prototypes for NetworkConfigStruct
void saveNetworkConfig(const NetworkConfigStruct *config);
void loadNetworkConfig(NetworkConfigStruct *config);

// Function prototypes for VpnConfigStruct
void saveVpnConfig(const VpnConfigStruct *config);
void loadVpnConfig(VpnConfigStruct *config);

// Function prototypes for MqttConfigStruct
void saveMqttConfig(const MqttConfigStruct *config);
void loadMqttConfig(MqttConfigStruct *config);

// Function prototypes for LogConfigStruct
void saveLogConfig(const LogConfigStruct *config);
void loadLogConfig(LogConfigStruct *config);
void serializeLogConfigToJson(const LogConfigStruct *config, cJSON *obj);
void deserializeLogConfigFromJson(LogConfigStruct *config, const cJSON *obj);

// Function prototypes for SystemConfigStruct
void saveSystemConfig(const SystemConfigStruct *config);
void loadSystemConfig(SystemConfigStruct *config);

void serializeNetworkConfigToJson(const NetworkConfigStruct *config, cJSON *obj);
void serializeSystemConfigToJson(const SystemConfigStruct *config, cJSON *obj);
void serializeMqttConfigToJson(const MqttConfigStruct *config, cJSON *obj, const char *suffix);
void serializeVpnConfigToJson(const VpnConfigStruct *config, cJSON *obj, const char *suffix);
void deserializeNetworkConfigFromJson(NetworkConfigStruct *config, const cJSON *obj);
void deserializeSystemConfigFromJson(SystemConfigStruct *config, const cJSON *obj);
void deserializeMqttConfigFromJson(MqttConfigStruct *config, const cJSON *obj, const char *suffix);
void deserializeVpnConfigFromJson(VpnConfigStruct *config, const cJSON *obj);

/*
// void updateConfiguration(WebServer &server, SystemConfigStruct &configSys, NetworkConfigStruct &configNet, VpnConfigStruct &configVpn, MqttConfigStruct &configMqtt);

// typedef CircularBuffer<char, 8024> LogConsoleType;
*/
void initNVS();
void getNvsStats(int *total, int *used);
void printNVSFreeSpace();
void eraseNVS();

void saveHwConfig(const ThisConfigStruct *config);
void saveJsonToNvs(const char *key, const cJSON *json);
cJSON *loadJsonFromNvs(const char *key);
void loadHwConfig(ThisConfigStruct *config);


/* ----- Define functions | START -----*/
#ifdef __cplusplus
extern "C"
{
#endif
  uint8_t temprature_sens_read();
#ifdef __cplusplus
}
#endif
uint8_t temprature_sens_read();

#define STRINGIFY(s) STRINGIFY1(s) // Don’t ask why. It has to do with the inner workings of the preprocessor.
#define STRINGIFY1(s) #s           // https://community.platformio.org/t/how-to-put-a-string-in-a-define-in-build-flag-into-a-libary-json-file/13480/6

// #define min(a, b) ((a) < (b) ? (a) : (b))

#endif // CONFIG_H