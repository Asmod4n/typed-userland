"""Mounts a file system at sys.argv[1] that takes every question and gives no answer, as a dead server does.
It ends after sys.argv[2] seconds. For root only: exit code 77 where the system does not allow it."""
import ctypes
import os
import struct
import sys
import time

place, seconds = sys.argv[1], float(sys.argv[2])
try:
    device = os.open("/dev/fuse", os.O_RDWR)
except OSError:
    sys.exit(77)
options = f"fd={device},rootmode=40000,user_id=0,group_id=0".encode()
if ctypes.CDLL(None).mount(b"dead", place.encode(), b"fuse", 0, options):
    sys.exit(77)
question = os.read(device, 1 << 17)
(number,) = struct.unpack("<Q", question[8:16])
(ahead,) = struct.unpack("<I", question[48:52])
answer = struct.pack("<IIIIHHIIHHI", 7, 31, ahead, 0, 12, 10, 65536, 1, 0, 0, 0) + bytes(28)
os.write(device, struct.pack("<IiQ", 16 + len(answer), 0, number) + answer)
print("ready", flush=True)
os.set_blocking(device, False)
end = time.monotonic() + seconds
while time.monotonic() < end:
    try:
        os.read(device, 1 << 17)
    except BlockingIOError:
        time.sleep(0.05)
    except OSError:
        break
