"""A stand-in for python-can: a bus that only writes down what is sent on it
and when, in the file $FAKE_CAN_LOG ("NANOSECONDS INTERFACE CHANNEL FRAME" a
line, the time a steady clock's). The channel "broken" cannot be opened, and
the frame 666 cannot be sent. (tests/canreplay_test.cpp, tests/drive/bench.py)
"""

import os
import time


class Message:
    def __init__(self, arbitration_id=0, is_extended_id=True, is_remote_frame=False, is_fd=False, bitrate_switch=False, dlc=None, data=None):
        self.id = ("%08X" if is_extended_id else "%03X") % arbitration_id
        self.said = "#R%d" % dlc if is_remote_frame else "#" + ("#%d" % bitrate_switch if is_fd else "") + bytes(data or b"").hex().upper()


class Bus:
    def __init__(self, interface=None, channel=None, fd=False):
        if channel == "broken":
            raise OSError("no such adapter")
        self.name, self.fd = "%s %s" % (interface, channel), fd
        self.log = open(os.environ["FAKE_CAN_LOG"], "a")

    def send(self, msg):
        now = time.monotonic_ns()
        if msg.id == "666":
            raise OSError("the adapter's queue is full")
        self.log.write("%d %s %s%s\n" % (now, self.name, msg.id, msg.said))
        self.log.flush()

    def shutdown(self):
        self.log.close()
