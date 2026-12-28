#!/usr/bin/env python3
"""A fake wpa_supplicant control socket, for trying abwifi on a PC (AB_WIFI_TEST).

    fake_wpa.py <ctrl dir> <iface> [connected|disconnected] [wpa_supplicant.conf]

With a file, the saved networks are read from it and written to it, like the real one does.

Networks around: bluebird-home (saved, password "correct-pass"), Willow (password "12345678"),
Cafe Open (open), Empresa (802.1X), a hidden one. A connection takes ~3 s; a wrong password ends in
CTRL-EVENT-SSID-TEMP-DISABLED reason=WRONG_KEY, like the real one.
"""
import copy, os, select, socket, sys, time

ctrl_dir, iface = sys.argv[1], sys.argv[2]
start_connected = len(sys.argv) < 4 or sys.argv[3] == "connected"
R8188EU = os.environ.get("FAKE_R8188EU") == "1"
T0 = time.time()

AROUND = [  # bssid, freq, signal, flags, ssid
    ("aa:bb:cc:00:00:01", 2437, -52, "[WPA2-PSK-CCMP][ESS]", "bluebird-home"),
    ("aa:bb:cc:00:00:02", 2462, -71, "[WPA-PSK-CCMP+TKIP][WPA2-PSK-CCMP+TKIP][WPS][ESS]", "Willow"),
    ("aa:bb:cc:00:00:03", 2412, -80, "[ESS]", "Cafe Open"),
    ("aa:bb:cc:00:00:04", 2412, -64, "[WPA2-EAP-CCMP][ESS]", "Enterprise"),
    ("aa:bb:cc:00:00:05", 2437, -77, "[WPA2-PSK-CCMP][ESS]", ""),
    ("aa:bb:cc:00:00:06", 2462, -88, "[WPA2-PSK-CCMP][ESS]", "bluebird-office"),
    ("aa:bb:cc:00:00:07", 2412, -84, "[WPA2-PSK-CCMP][ESS]", "Caf\\xc3\\xa9 Corner"),
]
PASSWORDS = {"bluebird-home": "correct-pass", "Willow": "12345678", "Cafe Open": None,
             "bluebird-office": "abcdefgh", "Rowan Hidden": "hidden123", "qqqq": "qqqqqqqq"}

saved = {0: {"ssid": "bluebird-home", "psk": "correct-pass", "key_mgmt": "WPA-PSK", "disabled": False}}
conf = sys.argv[4] if len(sys.argv) > 4 else None


def read_conf():
    global saved
    if not conf:
        return
    saved, n = {}, None
    for line in open(conf, encoding="utf-8", errors="replace"):
        line = line.strip()
        if line.startswith("network={"):
            n = {"ssid": "", "psk": None, "key_mgmt": "WPA-PSK", "disabled": False}
        elif line == "}" and n is not None:
            saved[len(saved)] = n
            n = None
        elif n is not None and "=" in line:
            k, v = line.split("=", 1)
            if k == "disabled":
                n[k] = v == "1"
            else:
                if k == "psk" and not v.startswith('"'):
                    n["coded"] = True
                n[k] = v.strip('"')


def write_conf():
    if not conf:
        return
    with open(conf, "w", encoding="utf-8") as f:
        f.write("ctrl_interface=/var/run/wpa_supplicant\nupdate_config=1\n")
        for n in saved.values():
            f.write('\nnetwork={\n\tssid="%s"\n' % n["ssid"])
            if n.get("psk"):
                f.write(("\tpsk=%s\n" if n.get("coded") else '\tpsk="%s"\n') % n["psk"])
            if n["key_mgmt"] != "WPA-PSK":
                f.write("\tkey_mgmt=%s\n" % n["key_mgmt"])
            if str(n.get("priority", "0")) != "0":
                f.write("\tpriority=%s\n" % n["priority"])
            if n["disabled"]:
                f.write("\tdisabled=1\n")
            f.write("}\n")


def best():
    """the network it would take by itself"""
    c = [(-int(n.get("priority", 0)), k) for k, n in networks.items() if not n["disabled"]]
    return min(c)[1] if c else None


read_conf()
networks = copy.deepcopy(saved)
next_id = len(networks)
if start_connected and best() is None:
    start_connected = False
state = {"wpa_state": "COMPLETED" if start_connected else "DISCONNECTED",
         "ssid": networks[best()]["ssid"] if start_connected else "", "ip": "192.168.0.4" if start_connected else "",
         "current": best() if start_connected else None}
timeline = []   # (time, action)
monitors = set()

path = os.path.join(ctrl_dir, iface)
os.makedirs(ctrl_dir, exist_ok=True)
if os.path.exists(path):
    os.unlink(path)
sock = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
sock.bind(path)


def event(text):
    for m in list(monitors):
        try:
            sock.sendto(("<3>" + text).encode(), m)
        except OSError:
            monitors.discard(m)


def unquote(v):
    v = v.strip()
    if v.startswith('"') and v.endswith('"'):
        return v[1:-1]
    try:
        return bytes.fromhex(v).decode("utf-8", "replace")
    except ValueError:
        return v


def connect(nid):
    net = networks.get(nid)
    timeline.clear()
    now = time.time()
    state.update(wpa_state="SCANNING", ssid="", ip="", current=None)
    if net is None:
        return
    around = net["ssid"] in [a[4] for a in AROUND] or net["ssid"] in ("Rowan Hidden", "qqqq")
    if not around:
        for i in range(1, 6):
            timeline.append((now + i * 1.2, ("notfound", nid)))
        return
    timeline.append((now + 1.0, ("state", "ASSOCIATING", net["ssid"])))
    timeline.append((now + 1.6, ("state", "4WAY_HANDSHAKE", net["ssid"])))
    right = PASSWORDS.get(net["ssid"], "x")
    ok = (right is None and net["key_mgmt"] == "NONE") or (right is not None and net.get("psk") == right)
    if ok:
        timeline.append((now + 2.2, ("completed", nid)))
        timeline.append((now + 3.2, ("ip", "192.168.0.%d" % (10 + nid))))
    else:
        timeline.append((now + 2.6, ("wrongkey", nid)))


def handle(cmd):
    global next_id, networks
    parts = cmd.split(" ", 3)
    c = parts[0]
    if c == "PING":
        return "PONG\n"
    if c == "ATTACH":
        return "OK\n"
    if c == "STATUS":
        out = "wpa_state=%s\n" % state["wpa_state"]
        if state["ssid"]:
            out = "bssid=aa:bb:cc:00:00:01\nfreq=2437\nssid=%s\nid=%s\nmode=station\npairwise_cipher=CCMP\n" \
                  "key_mgmt=WPA2-PSK\n" % (state["ssid"], state["current"]) + out
        if state["ip"]:
            out += "ip_address=%s\n" % state["ip"]
        return out + "address=11:22:33:44:55:66\nuuid=x\n"
    if c == "SIGNAL_POLL" and R8188EU:
        # r8188eu: its filter, once a second - the sequence the real stick answered (2026-12-22)
        seq = [0, 7, 37, 25, 17, 12, 8, 22, 15, 10, 7, 5, 4, 3, 2, 41, 28, 19]
        v = seq[int(time.time() - T0) % len(seq)]
        return "RSSI=%d\nLINKSPEED=65\nNOISE=9999\nFREQUENCY=2462\n" % v if state["wpa_state"] == "COMPLETED" else "FAIL\n"
    if c == "SIGNAL_POLL":
        return "RSSI=-58\nLINKSPEED=65\nNOISE=9999\nFREQUENCY=2437\n" if state["wpa_state"] == "COMPLETED" else "FAIL\n"
    if c == "SCAN":
        timeline.append((time.time() + 1.5, ("scanned",)))
        return "OK\n"
    if c == "SCAN_RESULTS":
        out = "bssid / frequency / signal level / flags / ssid\n"
        for a in AROUND:
            if R8188EU:  # it measures nothing in a scan
                a = (a[0], a[1], 2 if a[4] == state.get("ssid") else 0, a[3], a[4])
            out += "%s\t%d\t%d\t%s\t%s\n" % a
        return out
    if c == "LIST_NETWORKS":
        out = "network id / ssid / bssid / flags\n"
        for nid, n in sorted(networks.items()):
            flags = ("[CURRENT]" if state["current"] == nid else "") + ("[DISABLED]" if n["disabled"] else "")
            out += "%d\t%s\tany\t%s\n" % (nid, n["ssid"], flags)
        return out
    if c == "ADD_NETWORK":
        networks[next_id] = {"ssid": "", "psk": None, "key_mgmt": "WPA-PSK", "disabled": True}
        next_id += 1
        return "%d\n" % (next_id - 1)
    if c == "SET_NETWORK":
        nid, key, value = int(parts[1]), parts[2], parts[3]
        if nid not in networks:
            return "FAIL\n"
        networks[nid][key] = value == "1" if key == "disabled" else unquote(value) if key in ("ssid", "psk", "wep_key0") else value
        if key == "psk":
            networks[nid].pop("coded", None)
        return "OK\n"
    if c == "GET_NETWORK":
        nid, key = int(parts[1]), parts[2]
        n = networks.get(nid)
        if not n or key not in n or n[key] is None:
            return "FAIL\n"
        return "*" if key == "psk" else str(n[key])
    if c == "SELECT_NETWORK":
        nid = int(parts[1])
        if nid not in networks:
            return "FAIL\n"
        for k, n in networks.items():
            n["disabled"] = k != nid
        connect(nid)
        return "OK\n"
    if c in ("ENABLE_NETWORK", "DISABLE_NETWORK"):
        for k, n in networks.items():
            if parts[1] in ("all", str(k)):
                n["disabled"] = c == "DISABLE_NETWORK"
                if n["disabled"] and state["current"] == k:
                    state.update(wpa_state="DISCONNECTED", ssid="", ip="", current=None)
        if c == "ENABLE_NETWORK" and "no-connect" not in cmd and state["current"] is None and best() is not None:
            connect(best())
        return "OK\n"
    if c == "REMOVE_NETWORK":
        nid = int(parts[1])
        if networks.pop(nid, None) is None:
            return "FAIL\n"
        if state["current"] == nid:
            state.update(wpa_state="DISCONNECTED", ssid="", ip="", current=None)
        return "OK\n"
    if c == "SAVE_CONFIG":
        saved.clear()
        saved.update(copy.deepcopy(networks))
        write_conf()
        return "OK\n"
    if c == "RECONFIGURE":
        read_conf()
        networks = copy.deepcopy(saved)
        next_id = len(networks)
        if state["current"] not in networks:
            state.update(wpa_state="DISCONNECTED", ssid="", ip="", current=None)
            timeline.clear()
            if best() is not None:
                connect(best())
        return "OK\n"
    if c == "DISCONNECT":
        timeline.clear()
        state.update(wpa_state="DISCONNECTED", ssid="", ip="", current=None)
        return "OK\n"
    if c == "RECONNECT":
        if best() is not None:
            connect(best())
        return "OK\n"
    if c == "TERMINATE":
        return "OK\n"
    return "UNKNOWN COMMAND\n"


while True:
    now = time.time()
    for item in [t for t in timeline if t[0] <= now]:
        timeline.remove(item)
        a = item[1]
        if a[0] == "scanned":
            event("CTRL-EVENT-SCAN-RESULTS ")
        elif a[0] == "state":
            state.update(wpa_state=a[1], ssid=a[2])
        elif a[0] == "completed":
            state.update(wpa_state="COMPLETED", ssid=networks[a[1]]["ssid"], current=a[1])
            event("CTRL-EVENT-CONNECTED - Connection to aa:bb:cc:00:00:01 completed [id=%d id_str=]" % a[1])
        elif a[0] == "ip":
            state["ip"] = a[1]
        elif a[0] == "wrongkey":
            state.update(wpa_state="DISCONNECTED", ssid="")
            event("WPA: 4-Way Handshake failed - pre-shared key may be incorrect")
            event('CTRL-EVENT-SSID-TEMP-DISABLED id=%d ssid="%s" auth_failures=1 duration=10 reason=WRONG_KEY'
                  % (a[1], networks[a[1]]["ssid"]))
        elif a[0] == "notfound":
            event("CTRL-EVENT-NETWORK-NOT-FOUND")
    r, _, _ = select.select([sock], [], [], 0.05)
    if not r:
        continue
    data, addr = sock.recvfrom(4096)
    cmd = data.decode(errors="replace").strip()
    reply = handle(cmd)
    if cmd == "ATTACH":
        monitors.add(addr)
    sock.sendto(reply.encode(), addr)
    print("fake: %s -> %s" % (cmd, reply.split("\n")[0]), flush=True)
    if cmd == "TERMINATE":
        sock.close()
        os.unlink(path)
        sys.exit(0)
