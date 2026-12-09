"""User-space driver for the WCH CH340 USB-serial chip (no system driver needed).

Talks to the chip directly over USB with libusb (via pyusb), and presents it
as a pyserial port so tools like esptool can use it. Open it with the URL
"ch340://" (first CH340 found) or "ch340://1a86:7522".

Protocol details follow the Linux kernel's ch341.c driver.
"""
import threading
import time

import libusb_package
import usb.core
import usb.util
from serial.serialutil import SerialBase, SerialException, PortNotOpenError, Timeout

VID, PID = 0x1A86, 0x7522
EP_IN, EP_OUT = 0x82, 0x02

REQ_READ_VERSION = 0x5F
REQ_SERIAL_INIT = 0xA1
REQ_WRITE_REG = 0x9A
REQ_MODEM_CTRL = 0xA4

BIT_DTR = 0x20
BIT_RTS = 0x40

LCR_8N1 = 0xC0 | 0x03  # enable RX + TX, 8 data bits, no parity, 1 stop bit

CLKRATE = 48_000_000


def _clk_div(ps, fact):
    return 1 << (12 - 3 * ps - fact)


def baud_register(speed):
    """Compute the CH340 baud-rate register value (port of ch341_get_divisor)."""
    min_rates = [CLKRATE // (_clk_div(ps, 1) * 512) for ps in range(4)]
    max_bps = CLKRATE // (_clk_div(3, 0) * 2)
    speed = max(min_rates[0], min(speed, max_bps))
    fact = 1
    for ps in range(3, -1, -1):
        if speed > min_rates[ps]:
            break
    else:
        raise ValueError(f"unsupported baud rate {speed}")
    clk_div = _clk_div(ps, fact)
    div = CLKRATE // (clk_div * speed)
    if div < 9 or div > 255:
        div //= 2
        clk_div *= 2
        fact = 0
    if div < 2:
        raise ValueError(f"unsupported baud rate {speed}")
    # round to the closest achievable rate
    if (16 * CLKRATE // (clk_div * div) - 16 * speed
            >= 16 * speed - 16 * CLKRATE // (clk_div * (div + 1))):
        div += 1
    if fact == 1 and div % 2 == 0:
        div //= 2
        fact = 0
    # bit 7: send data immediately instead of waiting for a full 32-byte packet
    return ((0x100 - div) << 8) | (fact << 2) | ps | 0x80


class Serial(SerialBase):
    """pyserial-compatible port backed by a CH340 over libusb."""

    def open(self):
        if self.is_open:
            raise SerialException("Port is already open.")
        vid, pid = VID, PID
        spec = (self._port or "").replace("ch340://", "", 1).strip("/")
        if spec:
            v, p = spec.split(":")
            vid, pid = int(v, 16), int(p, 16)
        backend = libusb_package.get_libusb1_backend()
        dev = usb.core.find(idVendor=vid, idProduct=pid, backend=backend)
        if dev is None:
            raise SerialException(f"No CH340 found ({vid:04x}:{pid:04x}). Is the board plugged in?")
        self._dev = dev
        try:
            dev.set_configuration()
        except usb.core.USBError:
            pass  # already configured
        usb.util.claim_interface(dev, 0)

        self._ctrl_in(REQ_READ_VERSION, 0, 0, 2)
        self._ctrl_out(REQ_SERIAL_INIT, 0, 0)
        self._buf = bytearray()
        self._cond = threading.Condition()
        self._stop = False
        self.is_open = True
        self._reconfigure_port()
        self._update_modem()
        self._reader = threading.Thread(target=self._read_loop, daemon=True)
        self._reader.start()

    def close(self):
        if not self.is_open:
            return
        self._stop = True
        self._reader.join(timeout=1)
        try:
            usb.util.release_interface(self._dev, 0)
            usb.util.dispose_resources(self._dev)
        except usb.core.USBError:
            pass
        self.is_open = False

    # --- low-level USB helpers ---
    def _ctrl_out(self, req, value, index):
        self._dev.ctrl_transfer(0x40, req, value, index, None, timeout=1000)

    def _ctrl_in(self, req, value, index, length):
        return bytes(self._dev.ctrl_transfer(0xC0, req, value, index, length, timeout=1000))

    def _read_loop(self):
        while not self._stop:
            try:
                data = self._dev.read(EP_IN, 32 * 16, timeout=50)
            except usb.core.USBTimeoutError:
                continue
            except usb.core.USBError:
                if self._stop:
                    break
                time.sleep(0.05)
                continue
            if data:
                with self._cond:
                    self._buf.extend(data)
                    self._cond.notify_all()

    # --- pyserial interface ---
    def _reconfigure_port(self, force_update=False):
        if not self.is_open:
            return
        if self._bytesize != 8 or self._parity != "N" or self._stopbits != 1:
            raise ValueError("This driver only supports 8N1")
        self._ctrl_out(REQ_WRITE_REG, 0x1312, baud_register(int(self._baudrate)))
        self._ctrl_out(REQ_WRITE_REG, 0x2518, LCR_8N1)

    def _update_modem(self):
        bits = (BIT_DTR if self._dtr_state else 0) | (BIT_RTS if self._rts_state else 0)
        self._ctrl_out(REQ_MODEM_CTRL, (~bits) & 0xFF, 0)

    def set_dtr_rts_atomic(self, dtr, rts):
        """Change both lines in one USB command (esptool's 'tight' reset)."""
        self._dtr_state, self._rts_state = bool(dtr), bool(rts)
        if self.is_open:
            self._update_modem()

    def _update_dtr_state(self):
        if self.is_open:
            self._update_modem()

    def _update_rts_state(self):
        if self.is_open:
            self._update_modem()

    def _update_break_state(self):
        pass

    @property
    def in_waiting(self):
        if not self.is_open:
            raise PortNotOpenError()
        with self._cond:
            return len(self._buf)

    def read(self, size=1):
        if not self.is_open:
            raise PortNotOpenError()
        timeout = Timeout(self._timeout)
        with self._cond:
            while len(self._buf) < size:
                if timeout.expired():
                    break
                remaining = timeout.time_left()
                self._cond.wait(0.05 if remaining is None else min(remaining, 0.05))
            n = min(size, len(self._buf))
            out = bytes(self._buf[:n])
            del self._buf[:n]
        return out

    def write(self, data):
        if not self.is_open:
            raise PortNotOpenError()
        data = bytes(data)
        for i in range(0, len(data), 4096):
            self._dev.write(EP_OUT, data[i:i + 4096], timeout=5000)
        return len(data)

    def flush(self):
        pass

    def reset_input_buffer(self):
        with self._cond:
            self._buf.clear()

    def reset_output_buffer(self):
        pass

    @property
    def cts(self):
        return False

    @property
    def dsr(self):
        return False

    @property
    def ri(self):
        return False

    @property
    def cd(self):
        return False
