# sizeof() through the target compiler: takes the real flags from compile_commands.json, writes only an .s into work/
import json,re,shlex,subprocess,sys,os
import os; W=os.path.dirname(os.path.abspath(__file__))
cc=json.load(open('compile_commands.json'))
def sz(srcsuffix,types,extra=''):
    e=next(x for x in cc if x['file'].endswith(srcsuffix))
    a=shlex.split(e['command'])
    o=a.index('-o'); del a[o:o+2]
    a=[x for x in a if x not in('-c',e['file']) and not x.startswith(('-MF','-MD','-MT','-gdwarf','-ggdb'))]
    for t in types:
        s=f'#include "{e["file"]}"\n{extra}\nconst unsigned long long_marker_sz = 0; int probe_fn_sz(void); __asm__(""); char (*probe_err)[sizeof({t})] = 1.0;\n'
        p=W+'/p.c'; open(p,'w').write(s)
        r=subprocess.run(a+['-I',os.path.dirname(e['file']),'-fsyntax-only',p],cwd=e['directory'],capture_output=True,text=True)
        m=re.search(r"char \(\*\)\[(\d+)\]",r.stderr)
        print('%-34s %s'%(t,m[1] if m else '? '+r.stderr.strip().splitlines()[-1][:120] if r.stderr else '?'),flush=True)
sz('core/ble_dev.c',['dev_t_','ble_dev_t','ble_slot_t'])
sz('core/ble_task.c',['msg_t'])
sz('core/ble_cmd.c',['near_t'])
sz('core/devdb.c',['zb_device_t','zb_endpoint_t','zb_evt_t'])
sz('library/libclient.c',['zb_desc_t','ram_ent_t'])
sz('library/ssl_tls.c',['mbedtls_ssl_context','mbedtls_ssl_config','mbedtls_ssl_handshake_params','mbedtls_ssl_session','mbedtls_ssl_transform','mbedtls_x509_crt'])
sz('esp-tls/esp_tls_mbedtls.c',['struct esp_tls'])
sz('esp_http_client/esp_http_client.c',['struct esp_http_client'])
