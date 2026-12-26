# Dashboard v2 (`/dash`)

Archived design, not part of the firmware build. Run: `node new-dash/v2/server.mjs <device-ip> 3101`, without a device open
`http://localhost:3101/?mock=full`. The paths below describe how it was wired into the firmware (commit `a820636` of XZG_esp-idf).

Standalone full-screen status page (like `/login`): `websrc/html/dash.html`, `websrc/css/dash.css`, `websrc/js/dash.js`.
Linked from the sidebar (`l.db`, `data-full` = real page load, not SPA); the page links back to `/` (`p.db.back`).
Static files are public like every page; `/api` needs the login, a 401 sends the browser to `/login`. IP ACLs apply as usual.

Data: `/api?action=1&param=root|chip|radioInfo` (radioInfo polled every 10 s), SSE `/events` (`root_update`),
SSE `/log-stream` (log sink may be off: the card shows `p.db.logoff`, retry 5..60 s backoff). Both SSE streams close on
`visibilitychange` hidden / `pagehide` (the device allows only a few SSE clients) and reopen when visible.
Antennas in the scene = 1 + configured UART radios; BLE card only when `bleOn`.

Build: gulp `htmlgz` (dash.html), `scriptsgz` (dash.js), `dashCss` (cssnano without `reduceIdents`/`zindex`: the inline scene
SVG shares animation names). Dev: `node tools/web/devserver.mjs <ip> 3000` -> `/dash`, `/dash?mock=full|minimal|degraded`.
Scene art: `node new-dash/scene/gen.mjs`. Design notes: `new-dash/proto2/DESIGN.md`.

## Text keys
All visible text is i18next (`data-i18n` in the HTML, `i18next.t` in `adapt()`); units, IPs, chip names, `xzg`, `RST`/`BSL`, `U1`/`U2` stay literal.
Language = `localStorage["selected-lang"]` (same as the main UI), changes in another tab apply live.

### Reused keys (79)
| key | en | ru |
|---|---|---|
| `c.conn` | Connected | Подключено |
| `c.connecting` | Connecting | Подключение |
| `c.csp` | Speed | Скорость соединения |
| `c.cst` | Status | Статус подключения |
| `c.dis` | Disabled | Отключено |
| `c.disconn` | Disconnected | Отсоединен |
| `c.en` | Enabled | Включено |
| `c.host` | Device ID | Device ID |
| `c.init` | Initialized | Инициализировано |
| `c.mac` | MAC | MAC-адрес |
| `c.mode` | Mode | Режим |
| `c.nc` | No connection | Нет соединения |
| `l.bl` | BLE proxy | BLE-прокси |
| `l.mq` | MQTT | MQTT |
| `l.st` | Status | Статус |
| `p.ge.dev` | Device | Устройство |
| `p.ge.led.mode` | Work mode LED | Индикатор режима работы |
| `p.ge.led.night` | Night mode | Ночной режим - управление светодиодами по времени |
| `p.ge.led.pwr` | Power LED | Индикатор питания |
| `p.hw.brd` | Board | Плата |
| `p.lg.desc` | System log | Системный лог |
| `p.lg.l1` | Error | Ошибка |
| `p.lg.l2` | Warning | Предупреждение |
| `p.lg.l3` | Info | Информация |
| `p.lg.live` | Live | В эфире |
| `p.mq.broker.n` | Server | Сервер |
| `p.ne.ap` | Access point | Точка доступа |
| `p.ne.apBr` | Always on, bridged to Ethernet | Всегда включена, мост с Ethernet |
| `p.ne.apCh` | Channel | Канал |
| `p.ne.apCli` | Clients | Клиенты |
| `p.ne.dhcp` | DHCP | DHCP |
| `p.ne.dns` | DNS | DNS-сервер |
| `p.ne.gw` | Gateway | Шлюз |
| `p.ne.ip` | IPv4 | IP |
| `p.ne.ipv6` | IPv6 | IPv6 |
| `p.ne.mask` | Subnet | Маска |
| `p.ne.wifi.rssi` | RSSI | RSSI |
| `p.ne.wifi.sc` | Security | Безопасность |
| `p.ne.wifi.ssid` | SSID | SSID |
| `p.st.c.fv` | Firmware | FW версия |
| `p.st.c.hv` | Hardware | HW версия |
| `p.st.dic.cpu` | CPU load | Загрузка ЦП |
| `p.st.dic.cs` | cores | ядра |
| `p.st.dic.dm` | Model | Модель устройства |
| `p.st.dic.du` | Operating time | Время работы устройства |
| `p.st.dic.ef` | Processor | Процессор |
| `p.st.dic.efss` | File system | Файловая система |
| `p.st.dic.efte` | external | внешний |
| `p.st.dic.efti` | internal | внутренний |
| `p.st.dic.ehs` | Heap | Heap |
| `p.st.dic.ens` | NV storage | NV-хранилище |
| `p.st.dic.ent` | entries | записи |
| `p.st.dic.et` | Temperature | Температура |
| `p.st.dic.et1` | 1W Temperature | 1-Wire Температура |
| `p.st.dic.gcc` | GCC version | Версия GCC |
| `p.st.dic.idf` | ESP-IDF version | ESP-IDF version |
| `p.st.fu.fs` | Web interface files are outdated | Файлы веб-интерфейса устарели |
| `p.st.mq.since` | Connected for | Подключено уже |
| `p.st.mq.traffic` | Messages sent / received | Сообщений отправлено / получено |
| `p.st.te` | Ethernet | Ethernet |
| `p.st.tw` | WiFi | Wi-Fi |
| `p.st.wc.map` | AP | AP |
| `p.st.wc.mcl` | Client | Клиент |
| `p.st.wgc.ed` | Endpoint address | Адрес конечного устройства |
| `p.st.wgc.lip` | Local IP address | Локальный IP-адрес |
| `p.st.wgc.tt` | WireGuard | WireGuard |
| `p.st.zbc.su` | Connection time | Время подключения |
| `p.to.fm` | Flash Mode | Flash Mode |
| `p.to.fu.h` | Firmware update | Обновление прошивки |
| `p.to.fu.lat` | Latest version | Последняя версия |
| `p.uart.rc.ago` | {{s}} s ago | {{s}} с назад |
| `p.uart.rc.fw` | Firmware | Прошивка |
| `p.uart.rc.ieee` | IEEE address | IEEE-адрес |
| `p.uart.rc.model` | Chip model | Модель чипа |
| `p.uart.rc.nd` | Not detected | Не обнаружено |
| `p.uart.rc.proto` | Protocol | Протокол |
| `p.uart.rc.unk` | unknown | неизвестно |
| `p.uart.rc.upd` | Updated | Обновлено |
| `p.uart.traffic` | Traffic | Трафик |

### New keys (40, `p.db.*` + `l.db`)
Real translations: en, ru, uk, de. Other languages hold the English text until translated.
| key | en | ru |
|---|---|---|
| `l.db` | Dashboard | Панель |
| `p.db.act` | active | активен |
| `p.db.back` | Main page | Главная |
| `p.db.bld` | Build | Сборка |
| `p.db.br` | UART bridge | UART-мост |
| `p.db.busy` | busy | занят |
| `p.db.cap` | Capabilities | Возможности |
| `p.db.flash` | Flash | Флеш-память |
| `p.db.hs` | handshake | рукопожатие |
| `p.db.hwa` | automatic | автоматически |
| `p.db.hwc` | needs confirmation | требует подтверждения |
| `p.db.hwd` | Board detection | Определение платы |
| `p.db.hwm` | manual | вручную |
| `p.db.hwu` | set by user | задано пользователем |
| `p.db.inact` | inactive | неактивен |
| `p.db.logoff` | Live log is off: enable the SSE sink on the Logs page | Живой журнал выключен: включите вывод SSE на странице «Журналы» |
| `p.db.merr` | Model error | Ошибка модели |
| `p.db.mod` | Module {{n}} | Модуль {{n}} |
| `p.db.net` | Network connections | Сетевые подключения |
| `p.db.no` | no | нет |
| `p.db.nolog` | No events yet | Событий пока нет |
| `p.db.pins` | Control lines | Линии управления |
| `p.db.prod` | Product | Продукт |
| `p.db.radio` | Radio interfaces | Радиоинтерфейсы |
| `p.db.recon` | reconnecting | переподключение |
| `p.db.rtt` | Response time | Время ответа |
| `p.db.sinks` | Log outputs | Выводы журнала |
| `p.db.sinkv` | {{on}} on, {{bad}} failing | {{on}} вкл., {{bad}} с ошибкой |
| `p.db.stk` | Stack type | Тип стека |
| `p.db.trn` | Transport | Транспорт |
| `p.db.type` | Type | Тип |
| `p.db.ud` | d | д |
| `p.db.ug` | Universal Gateway | Универсальный шлюз |
| `p.db.uh` | h | ч |
| `p.db.um` | m | м |
| `p.db.us` | s | с |
| `p.db.valid` | Valid | Корректно |
| `p.db.web` | Web interface | Веб-интерфейс |
| `p.db.why` | Reason | Причина |
| `p.db.yes` | yes | да |

Also used: `p.to.fu.st.<updState>` (falls back to the raw state), `p.db.ud|uh|um|us` (duration units).
