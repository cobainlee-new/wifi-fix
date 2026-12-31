#!/usr/bin/env python3
# For the test of "Test the connection": this container's way out goes to ADDRESS on its own network, and with "old" the
# kernel knows an answer of it from before, although nobody has that address. Needs --cap-add NET_ADMIN.
#   router.py ADDRESS [old]
import fcntl, socket, struct, sys

SIOCADDRT, SIOCDELRT, SIOCSARP = 0x890B, 0x890C, 0x8955
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
address = lambda a: struct.pack("=HH4s8x", socket.AF_INET, 0, socket.inet_aton(a))


def route(what, via):
    # struct rtentry: pad1, dst, gateway, genmask, flags (up, gateway)
    fcntl.ioctl(s, what, struct.pack("@L16s16s16sH50x", 0, address("0.0.0.0"), address(via), address("0.0.0.0"), 3).ljust(120, b"\0"))


with open("/proc/net/route") as f:
    now = [l.split() for l in f if l.split()[1:2] == ["00000000"]]
for r in now:
    route(SIOCDELRT, socket.inet_ntoa(struct.pack("<L", int(r[2], 16))))
route(SIOCADDRT, sys.argv[1])
if "old" in sys.argv[2:]:
    # struct arpreq: address, hardware address, flags (complete), mask, device
    fcntl.ioctl(s, SIOCSARP, struct.pack("=16sH14si16s16s", address(sys.argv[1]), 1, bytes.fromhex("02aabbccddee"), 2, b"", b"eth0"))
