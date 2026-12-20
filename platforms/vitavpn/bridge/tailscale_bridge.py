import http.server
import json
import select
import socket
import struct
import subprocess
import sys
import threading

SOCKS_PORT = 1055
API_PORT = 10551
DISCOVER_PORT = 10550

def recv_exact(sock, n):
    buf = bytearray()
    while len(buf) < n:
        chunk = sock.recv(n - len(buf))
        if not chunk:
            return None
        buf.extend(chunk)
    return bytes(buf)

def relay_loop(a, b):
    try:
        while True:
            r, _, _ = select.select([a, b], [], [], 60)
            if not r:
                break
            for s in r:
                data = s.recv(16384)
                if not data:
                    return
                dst = b if s is a else a
                dst.sendall(data)
    except Exception:
        pass
    finally:
        for s in (a, b):
            try:
                s.close()
            except Exception:
                pass

def handle_socks5(client, addr):
    try:
        client.settimeout(10)
        hdr = recv_exact(client, 2)
        if not hdr or hdr[0] != 5:
            client.close()
            return
        nmethods = hdr[1]
        if nmethods > 0:
            recv_exact(client, nmethods)
        client.sendall(b"\x05\x00")
        req = recv_exact(client, 4)
        if not req or req[0] != 5 or req[1] != 1:
            client.sendall(b"\x05\x07\x00\x01\x00\x00\x00\x00\x00\x00")
            client.close()
            return
        atyp = req[3]
        if atyp == 1:
            raw_ip = recv_exact(client, 4)
            host = socket.inet_ntoa(raw_ip)
        elif atyp == 3:
            ln = recv_exact(client, 1)[0]
            host = recv_exact(client, ln).decode("utf-8", "replace")
        elif atyp == 4:
            raw_ip = recv_exact(client, 16)
            host = socket.inet_ntop(socket.AF_INET6, raw_ip)
        else:
            client.sendall(b"\x05\x08\x00\x01\x00\x00\x00\x00\x00\x00")
            client.close()
            return
        port = struct.unpack("!H", recv_exact(client, 2))[0]
        remote = socket.create_connection((host, port), timeout=10)
        remote.settimeout(None)
        client.settimeout(None)
        client.sendall(b"\x05\x00\x00\x01\x00\x00\x00\x00\x00\x00")
        print(f"[SOCKS5] {addr[0]} -> {host}:{port}", flush=True)
        relay_loop(client, remote)
    except Exception:
        try:
            client.sendall(b"\x05\x05\x00\x01\x00\x00\x00\x00\x00\x00")
        except Exception:
            pass
        try:
            client.close()
        except Exception:
            pass

def run_socks_server():
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("0.0.0.0", SOCKS_PORT))
    srv.listen(64)
    print(f"[VitaScale Bridge] SOCKS5 listening on 0.0.0.0:{SOCKS_PORT}", flush=True)
    while True:
        c, a = srv.accept()
        threading.Thread(target=handle_socks5, args=(c, a), daemon=True).start()

def run_udp_discovery():
    u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    u.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    u.bind(("0.0.0.0", DISCOVER_PORT))
    print(f"[VitaScale Bridge] UDP discovery listening on 0.0.0.0:{DISCOVER_PORT}", flush=True)
    while True:
        try:
            data, a = u.recvfrom(256)
            if data.startswith(b"VITASCALE_DISCOVER"):
                reply = f"VITASCALE_OK:{SOCKS_PORT}:{API_PORT}".encode("ascii")
                u.sendto(reply, a)
                print(f"[DISCOVER] Replied to PS Vita at {a[0]}:{a[1]}", flush=True)
        except Exception:
            pass

def get_tailscale_peers():
    devices = []
    try:
        out = subprocess.check_output(["tailscale", "status", "--json"], stderr=subprocess.DEVNULL, timeout=5)
        st = json.loads(out.decode("utf-8", "replace"))
        self_node = st.get("Self")
        if isinstance(self_node, dict):
            ips = self_node.get("TailscaleIPs") or []
            devices.append({
                "hostname": self_node.get("HostName", "this-pc"),
                "name": self_node.get("DNSName", "").rstrip("."),
                "ip": ips[0] if ips else "",
                "os": self_node.get("OS", ""),
                "online": True,
                "exit_node": bool(self_node.get("ExitNodeOption", False))
            })
        peers = st.get("Peer") or {}
        for _, p in peers.items():
            if not isinstance(p, dict):
                continue
            ips = p.get("TailscaleIPs") or []
            devices.append({
                "hostname": p.get("HostName", ""),
                "name": p.get("DNSName", "").rstrip("."),
                "ip": ips[0] if ips else "",
                "os": p.get("OS", ""),
                "online": bool(p.get("Online", False)),
                "exit_node": bool(p.get("ExitNodeOption", False))
            })
    except Exception:
        pass
    return {"devices": devices}

class PeersHandler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path.startswith("/peers"):
            payload = json.dumps(get_tailscale_peers()).encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(payload)))
            self.end_headers()
            self.wfile.write(payload)
        else:
            self.send_response(200)
            self.end_headers()
            self.wfile.write(b"VitaScale Bridge OK")

    def log_message(self, format, *args):
        return

def main():
    threading.Thread(target=run_udp_discovery, daemon=True).start()
    api = http.server.ThreadingHTTPServer(("0.0.0.0", API_PORT), PeersHandler)
    threading.Thread(target=api.serve_forever, daemon=True).start()
    print(f"[VitaScale Bridge] Tailnet Peers API on 0.0.0.0:{API_PORT}/peers", flush=True)
    run_socks_server()

if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        sys.exit(0)
