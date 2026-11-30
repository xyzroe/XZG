"""Noise client (noiseprotocol, same calls as aioesphomeapi's frame helper) against the C responder.
The aioesphomeapi helper is Cython-typed to a real APIConnection, so the client side is replicated here."""
import os, socket, subprocess, sys, time
from noise.connection import NoiseConnection, Keypair

PORT = 16053
PSK = bytes(range(1, 33))
PROLOGUE = b"NoiseAPIInit\x00\x00"


def rd(s, n):
    b = b""
    while len(b) < n:
        c = s.recv(n - len(b))
        assert c, "closed"
        b += c
    return b


def frame(s):
    h = rd(s, 3)
    assert h[0] == 1, h
    return rd(s, (h[1] << 8) | h[2])


def send_data(s, proto, t, body):
    ct = proto.encrypt(bytes([t >> 8, t & 255, len(body) >> 8, len(body) & 255]) + body)
    s.sendall(bytes([1, len(ct) >> 8, len(ct) & 255]) + ct)


def recv_data(s, proto):
    m = proto.decrypt(frame(s))
    return (m[0] << 8) | m[1], m[4:4 + ((m[2] << 8) | m[3])]


def run(psk, srv_bin, ok):
    srv = subprocess.Popen([srv_bin, str(PORT), PSK.hex()], stderr=subprocess.DEVNULL)
    for _ in range(50):  # wait for the server to listen
        try:
            s = socket.create_connection(("127.0.0.1", PORT), timeout=5)
            break
        except ConnectionRefusedError:
            time.sleep(0.1)
    else:
        srv.kill()
        raise SystemExit("server did not start")
    try:
        p = NoiseConnection.from_name(b"Noise_NNpsk0_25519_ChaChaPoly_SHA256")
        p.set_as_initiator()
        p.set_psks(psk)
        p.set_prologue(PROLOGUE)
        p.start_handshake()
        m1 = p.write_message()
        s.sendall(b"\x01\x00\x00" + bytes([1, 0, len(m1) + 1, 0]) + m1)  # hello + handshake in one push
        hello = frame(s)
        assert hello == b"\x01testnode\x00AA:BB:CC:DD:EE:FF\x00", hello
        hs = frame(s)
        if not ok:
            assert hs[0] == 1 and hs[1:] == b"Handshake MAC failure", hs
            print("OK wrong key -> 'Handshake MAC failure' error frame")
            return
        assert hs[0] == 0 and len(hs) == 49, hs
        p.read_message(hs[1:])
        assert p.handshake_finished
        enc, dec = p.noise_protocol.cipher_state_encrypt, p.noise_protocol.cipher_state_decrypt
        class W:  # per-direction wrappers using the split cipher states
            encrypt = staticmethod(lambda d: enc.encrypt_with_ad(b"", d))
            decrypt = staticmethod(lambda d: dec.decrypt_with_ad(b"", d))
        send_data(s, W, 7, b"")
        assert recv_data(s, W) == (8, b"")
        send_data(s, W, 9, b"")
        t, d = recv_data(s, W)
        assert t == 10 and d[2:10] == b"testnode", (t, d)
        assert recv_data(s, W) == (7, b"")
        big = os.urandom(1000)
        for _ in range(3):
            send_data(s, W, 1000, big)
            assert recv_data(s, W) == (1001, big)
        print("OK handshake, ping/pong, deviceinfo, server ping, 3x1000B echo")
    finally:
        s.close()
        srv.terminate()
        srv.wait()


run(PSK, os.path.abspath(sys.argv[1]), True)
run(bytes(32), os.path.abspath(sys.argv[1]), False)
print("ALL PASS")
