# From the Mac, not from a board: server flight size and record sizes for TLS 1.2 / 1.3
import ssl,socket,sys
def run(h,v,sni=True):
    c=ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT); c.check_hostname=False; c.verify_mode=ssl.CERT_NONE
    c.minimum_version=c.maximum_version=v
    s=socket.create_connection((h,443),6); s.settimeout(6)
    i,o=ssl.MemoryBIO(),ssl.MemoryBIO(); t=c.wrap_bio(i,o,server_hostname=h if sni else None)
    raw=b''
    while True:
        try: t.do_handshake(); break
        except ssl.SSLWantReadError:
            s.sendall(o.read()); d=s.recv(16384)
            if not d: raise OSError('closed')
            raw+=d; i.write(d)
    s.sendall(o.read()); hs=len(raw)
    p=0; rec=[]
    while p+5<=len(raw): l=int.from_bytes(raw[p+3:p+5],'big'); rec.append((raw[p],l)); p+=5+l
    t.write(b'GET / HTTP/1.1\r\nHost: '+h.encode()+b'\r\nUser-Agent: x\r\nConnection: close\r\n\r\n'); s.sendall(o.read())
    app=b''
    try:
        while len(app)<200000:
            d=s.recv(16384)
            if not d: break
            app+=d
    except OSError: pass
    p=0; ar=[]
    while p+5<=len(app): l=int.from_bytes(app[p+3:p+5],'big'); ar.append(l); p+=5+l
    chain=[len(x) for x in t.get_unverified_chain()] if hasattr(t,'get_unverified_chain') else [len(t.getpeercert(True))]
    print(h,t.version(),t.cipher()[0],'chain',chain,'handshake',hs,'records',rec,'largest app record',max(ar or [0]),flush=True)
for h in ['github.com','release-assets.githubusercontent.com','raw.githubusercontent.com','api.telegram.org','ntfy.sh','hooks.slack.com','maker.ifttt.com','api.pushover.net']:
    for v in (ssl.TLSVersion.TLSv1_2,ssl.TLSVersion.TLSv1_3):
        try: run(h,v)
        except Exception as e: print(h,v.name,'FAIL',str(e)[:110],flush=True)
    try: run(h,ssl.TLSVersion.TLSv1_2,False)
    except Exception as e: print(h,'no SNI FAIL',str(e)[:110],flush=True)
