"""pyftdi's SPI, with the simulated device of sensor.py on every cable."""

import sensor


class Port:
    def __init__(self, what):
        self.what = what

    def exchange(self, out, readlen=0, duplex=False):
        assert duplex and readlen == len(out)
        sensor.log(self.what)
        return bytearray(sensor.spi(bytes(out)))


class SpiController:
    def __init__(self, cs_count=1):
        self.cs_count = cs_count

    def configure(self, url):
        self.url = url

    def get_port(self, cs, freq, mode):
        assert cs < self.cs_count
        return Port("%s cs %d %d Hz mode %d" % (self.url, cs, freq, mode))
