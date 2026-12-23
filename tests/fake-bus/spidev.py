"""Python's spidev, with the simulated device of sensor.py on every bus."""

import sensor


class SpiDev:
    def open(self, bus, device):
        self.where = "%d.%d" % (bus, device)

    def xfer2(self, data):
        sensor.log("spidev %s %d Hz mode %d" % (self.where, self.max_speed_hz, self.mode))
        return list(sensor.spi(bytes(data)))
