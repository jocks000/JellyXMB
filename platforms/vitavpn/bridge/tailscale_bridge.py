import http.server
import json
import re
import select
import socket
import struct
import subprocess
import sys
import threading
import time

SOCKS_PORT = 1055
API_PORT = 10551
DISCOVER_PORT = 10550

g_auth_url = ""
g_auth_lock = threading.Lock()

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
    print(f"[VitaVPN Bridge] SOCKS5 listening on 0.0.0.0:{SOCKS_PORT}", flush=True)
    while True:
        c, a = srv.accept()
        threading.Thread(target=handle_socks5, args=(c, a), daemon=True).start()

def run_udp_discovery():
    u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    u.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    u.bind(("0.0.0.0", DISCOVER_PORT))
    print(f"[VitaVPN Bridge] UDP discovery listening on 0.0.0.0:{DISCOVER_PORT}", flush=True)
    while True:
        try:
            data, a = u.recvfrom(256)
            if data.startswith(b"VITASCALE_DISCOVER") or data.startswith(b"VITAVPN_DISCOVER"):
                reply = f"VITASCALE_OK:{SOCKS_PORT}:{API_PORT}".encode("ascii")
                u.sendto(reply, a)
                print(f"[DISCOVER] Replied to PS Vita at {a[0]}:{a[1]}", flush=True)
        except Exception:
            pass

def get_tailscale_status():
    global g_auth_url
    info = {
        "logged_in": False,
        "state": "Unknown",
        "user": "",
        "tailnet": "",
        "ip": "",
        "auth_url": "",
        "peer_count": 0
    }
    try:
        out = subprocess.check_output(["tailscale", "status", "--json"], stderr=subprocess.DEVNULL, timeout=5)
        st = json.loads(out.decode("utf-8", "replace"))
        state = st.get("BackendState", "Unknown")
        info["state"] = state
        info["logged_in"] = (state == "Running")
        auth_url = st.get("AuthURL") or ""
        with g_auth_lock:
            if auth_url:
                g_auth_url = auth_url
            elif info["logged_in"]:
                g_auth_url = ""
            info["auth_url"] = auth_url or g_auth_url
        ct = st.get("CurrentTailnet") or {}
        info["tailnet"] = ct.get("Name", "")
        sn = st.get("Self") or {}
        ips = sn.get("TailscaleIPs") or []
        info["ip"] = ips[0] if ips else ""
        uid = str(sn.get("UserID", ""))
        u = (st.get("User") or {}).get(uid, {})
        info["user"] = u.get("LoginName") or u.get("DisplayName") or info["tailnet"]
        peers = st.get("Peer") or {}
        info["peer_count"] = len(peers) + (1 if info["ip"] else 0)
    except Exception:
        pass
    return info

def trigger_tailscale_oauth(force_reauth=False):
    global g_auth_url
    def _worker():
        global g_auth_url
        cmd = ["tailscale", "up", "--force-reauth"] if force_reauth else ["tailscale", "up"]
        try:
            proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            t0 = time.time()
            while time.time() - t0 < 20:
                line = proc.stdout.readline()
                if not line:
                    break
                m = re.search(r"https://login\.tailscale\.com/\S+", line)
                if m:
                    with g_auth_lock:
                        g_auth_url = m.group(0).strip()
                    print(f"[OAUTH] Tailscale Login URL: {g_auth_url}", flush=True)
                    break
        except Exception:
            pass
    threading.Thread(target=_worker, daemon=True).start()
    for _ in range(20):
        st = get_tailscale_status()
        if st["auth_url"]:
            return st
        time.sleep(0.25)
    return get_tailscale_status()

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

class BridgeHandler(http.server.BaseHTTPRequestHandler):
    def send_json(self, obj):
        payload = json.dumps(obj).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(payload)))
        self.end_headers()
        self.wfile.write(payload)

    def do_GET(self):
        if self.path.startswith("/peers"):
            self.send_json(get_tailscale_peers())
        elif self.path.startswith("/tailscale/status"):
            self.send_json(get_tailscale_status())
        elif self.path.startswith("/tailscale/login"):
            force = ("force=1" in self.path)
            st = get_tailscale_status()
            if force or not st["logged_in"]:
                st = trigger_tailscale_oauth(force_reauth=force)
            self.send_json(st)
        elif self.path.startswith("/tailscale/logout"):
            try:
                subprocess.run(["tailscale", "logout"], stderr=subprocess.DEVNULL, stdout=subprocess.DEVNULL, timeout=5)
            except Exception:
                pass
            with g_auth_lock:
                global g_auth_url
                g_auth_url = ""
            self.send_json(get_tailscale_status())
        else:
            self.send_json({"ok": True})

    def log_message(self, format, *args):
        return

def main():
    threading.Thread(target=run_udp_discovery, daemon=True).start()
    api = http.server.ThreadingHTTPServer(("0.0.0.0", API_PORT), BridgeHandler)
    threading.Thread(target=api.serve_forever, daemon=True).start()
    print(f"[VitaVPN Bridge] Tailscale OAuth & Status API on 0.0.0.0:{API_PORT}", flush=True)
    run_socks_server()

if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        sys.exit(0)
