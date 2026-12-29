"""Architecture diagram, drawn with open-diagram (https://github.com/lukendeasy/open-diagram).
Regenerate: pip install open-diagram (Python >= 3.10); python3 docs/diagrams/architecture.py
Writes architecture.svg next to this script (no browser needed)."""
import os
from open_diagram import Diagram, Panel, Tiles, Theme

# Phone-friendly: narrow vertical layout, large text, opaque white background.
T = Theme(title=24, subtitle=16, panel_title=19, panel_sub=15, tile=17, tile_sub=15, body=15, small=15, legend=15, min_text=14)
def P(title, items, sub=None):
    return Panel(title, Tiles(items, cols=1), sub=sub)
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "architecture")

from open_diagram import Tile
d = Diagram("XZG firmware", subtitle="Application and its ESP-IDF components", theme=T, legend=False, routing="orthogonal")
(fw,), (comp,) = d.rows([
    [P("XZG application", ["Web UI", "Ethernet, Wi-Fi, VPN", "MQTT, Home Assistant", "Safe updates, loader", "UART to TCP bridge"])],
    [Panel("ESP-IDF components", Tiles([
        Tile("Zigbee coordinator", sub="xzg_zigbee_coordinator"),
        Tile("Radio: detect, control, flash", sub="xzg_radio_component"),
        Tile("Bluetooth: sensors, BLE proxy", sub="xzg_ble_component"),
        Tile("Infrared: learn, send codes", sub="xzg_ir_component"),
        Tile("Automations: JSON rules", sub="xzg_automation_component"),
    ], cols=1))],
], gap=52)
d.link(fw, comp, label="uses")
d.save(OUT, png=False)
