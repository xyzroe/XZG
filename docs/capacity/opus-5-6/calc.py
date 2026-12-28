#!/usr/bin/env python3
"""Ёмкость XZG: расчёт для README.md. Все величины в КБ = 1024 Б. Запуск: python3 calc.py"""
# --- база: свободная внутренняя RAM под нагрузкой страниц, 0 устройств, BLE-парсер + Zigbee + MQTT + IR + мост :8765
BASE = {                       # (КБ, основание)
    'esp32':      47.0,        # M 42 КБ с 12 сохранёнными BLE-устройствами (.79, SPIRAM=n) + 12*0.42; сверка: M 35 КБ при 32 -> 48
    'esp32-solo': 53.0,        # C: +3.3 статики по map, +2.5 стеки IDLE1/ipc1; 8 КБ RTC fast не считались
    'esp32-ps':   71.0,        # M 66 КБ с 12 сохранёнными + 12*0.42
    's3':        100.0,        # E: M 148 (S3+PSRAM, прокси, старая прошивка) - IR/IPv6 ~18..23 - 25 (цена отсутствия PSRAM на ESP32)
    's3-ps':     125.0,        # E: то же без вычета 25
}
MQTT = 11.5                    # M: шаг mqtt 11.8 тыс. байт
IR = 9.0                       # M: шаг ir 10.0-10.3 тыс. байт при заданных пинах (10 КБ); без пинов остаётся ~1 КБ (очередь): выигрыш A/B/E/F
BRIDGE = 5.8                   # M: мост :8765, можно выключить
# --- устройство, внутренняя RAM
ZB, ZB_MQTT, BLE = 2.0, 0.25, 0.45
ZB_PS = 0.10                   # M: 150 устройств на плате с PSRAM ~ -15 КБ внутренней
# --- резерв, который должен оставаться
R_WORK = 24.0                  # = ZB_HEAP_RESERVE компонента: веб, discovery, порог остановки BLE 10 КБ
R_LIMIT = 14.0                 # порог 10 КБ + буфер файла 4 КБ: предел, ниже BLE остановится
WEB = 4.0
TLS = {'nover': 34.0, 'ver': 37.0}       # пик одного HTTPS со стеком задачи, без PSRAM
TLS_PS = {'nover': 20.0, 'ver': 21.0}    # с PSRAM: стек 10 + мелкие блоки + сокет
BLE_CAP = 32                   # CONFIG_XZG_BLE_PARSE_MAX_DEV
RADIO = 200                    # Z-Stack CC2652/CC1352: устройств Zigbee 3.0
BOARDS = [ # имя, база, PSRAM МБ (доступно), flash МБ
 ('esp32-4mb, без PSRAM','esp32',0,4),('esp32-4mb-solo, без PSRAM','esp32-solo',0,4),('esp32-8mb / 16mb, без PSRAM','esp32',0,8),
 ('esp32-4mb + PSRAM','esp32-ps',4,4),('esp32-8mb / 16mb + PSRAM 2 МБ','esp32-ps',2,8),('esp32-8mb / 16mb + PSRAM 4-8 МБ','esp32-ps',4,8),
 ('esp32s3-4mb, без PSRAM','s3',0,4),('esp32s3-8mb / 16mb, без PSRAM','s3',0,8),
 ('esp32s3-4mb + PSRAM 2 МБ','s3-ps',2,4),('esp32s3-8mb / 16mb + PSRAM 2 МБ','s3-ps',2,8),('esp32s3-8mb / 16mb-octal, PSRAM 8 МБ','s3-ps',8,8)]

def flash_zb(fl, ir):          # persist: резерв 16, кэш описаний 40, BLE 8, IR 40 (около 10 кодов по блоку), 4.4 на запись
    if fl >= 8: return 400
    return int((256-16-40-8-(40 if ir else 0))/4.4)
def fw_zb(ps, fl):             # zigbee_auto_max_devices()
    ram = 24 if not ps else 48 if ps < 1 else 200 if ps < 3 else 400
    return min(ram, 48 if fl == 4 else 400)

def free(b, ps, mqtt, z, t, ir_free=0):
    per = ZB_PS if ps else ZB
    return BASE[b] + (0 if mqtt else MQTT) + ir_free - z*(per + (ZB_MQTT if mqtt and not ps else 0)) - t*BLE
def cap(b, ps, fl, share, mqtt, https, ir, tls='nover', limit=False, ir_free=0):
    need = (TLS_PS if ps else TLS)[tls] + (0 if limit else WEB) if https else (R_LIMIT if limit else R_WORK)
    best = (0, 0, 0, 'RAM', 0)
    for n in range(1, 700):
        t = int(n*(1-share)+1e-9); z = n-t
        why = None
        if t > BLE_CAP: why = 'лимит 32 BLE'
        elif z > fw_zb(ps, fl) and fw_zb(ps, fl) <= flash_zb(fl, ir): why = f'лимит прошивки {fw_zb(ps, fl)} Zigbee'
        elif z > flash_zb(fl, ir): why = 'flash (persist)'
        elif z > RADIO: why = 'радио'
        elif free(b, ps, mqtt, z, t, ir_free) < need: why = 'RAM'
        if why: return best[:3] + (why, free(b, ps, mqtt, best[1], best[2], ir_free) - need)
        best = (n, z, t, '', 0)
SC = [('A',.8,0,1,0),('B',.8,1,0,0),('C',.8,0,1,1),('D',.8,1,0,1),('E',.5,0,1,0),('F',.5,1,0,0),('G',.5,0,1,1),('H',.5,1,0,1)]
def table(title, **kw):
    print(f'\n### {title}\n| Плата | '+' | '.join(s[0] for s in SC)+' |\n|'+'---|'*9)
    for n,b,ps,fl in BOARDS:
        r = []
        for s,sh,mq,ht,ir in SC:
            k = dict(kw)
            k['ir_free'] = (0 if ir else IR) + k.pop('extra', 0)
            c = cap(b,ps,fl,sh,mq,ht,ir,**k); r.append(f'{c[0]} ({c[1]}+{c[2]})')
        print(f'| {n} | '+' | '.join(r)+' |')
if __name__ == '__main__':
    table('Рекомендуемый максимум сейчас, HTTPS без проверки сертификата')
    table('То же, HTTPS с проверкой (CA bundle)', tls='ver')
    table('Предел без запаса', limit=True)
    table('Мост :8765 выключен', extra=BRIDGE)
    table('База хуже на 6 КБ (чувствительность)', extra=-6)
    print('\n### Ограничение и свободно сверх резерва, КБ\n| Плата | '+' | '.join(s[0] for s in SC)+' |\n|'+'---|'*9)
    for n,b,ps,fl in BOARDS:
        print(f'| {n} | '+' | '.join('%s, +%.0f'%cap(b,ps,fl,sh,mq,ht,ir,ir_free=0 if ir else IR)[3:] for s,sh,mq,ht,ir in SC)+' |')
