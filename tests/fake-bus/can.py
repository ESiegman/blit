"""python-can, with the simulated device of sensor.py on every bus."""

import queue
import time

import sensor


class Message:
    is_remote_frame = is_error_frame = False

    def __init__(self, arbitration_id=0, is_extended_id=True, is_fd=False, data=b""):
        self.arbitration_id, self.is_extended_id, self.is_fd, self.data = arbitration_id, is_extended_id, is_fd, data
        self.timestamp = time.time()


class Bus:
    def __init__(self, interface, channel, bitrate=0):
        sensor.log("can %s %s %d" % (interface, channel, bitrate))
        self.came = queue.Queue()

    def recv(self, timeout=None):
        return self.came.get()

    def send(self, m):
        for id, data in sensor.can_answer(m.arbitration_id, bytes(m.data)):
            self.came.put(Message(id, False, False, data))
