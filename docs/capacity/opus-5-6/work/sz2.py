import re
s=open(__file__.replace('sz2.py','sz.py')).read().split("sz('core/ble_dev.c'")[0]
exec(s); sz('driver/ir_task.c',['msg_t']); sz('driver/ir_rmt.c',['rx_buf_t'])
