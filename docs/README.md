# vscpl2drv-rpi-veml7700

<img src="images/logo_100.png" alt="VSCP logo" width="100">

**vscpl2drv-rpi-veml7700** is a VSCP Level II driver that reads [VEML7700](https://www.vishay.com/en/product/84286/) high accuracy ambient light sensors on the I²C bus and sends the illuminance in lux as VSCP measurement events.

* Raspberry Pi with 32-bit (armhf) or 64-bit (arm64) Raspberry Pi OS, and any other Linux computer with I²C.
* Uses the kernel's i2c-dev interface: no wiringPi, pigpio or other library, and no root rights.
* Finds the sensors by itself: every I²C bus with a VEML7700 at address 0x10 is used.
* Picks the gain and integration time that fit the light, from 0.0042 lx per count in the dark to 140 000 lx in sunlight.
* Reports at the interval you set.
* Any measurement class: CLASS1.MEASUREMENT (float, string or normalized integer), CLASS1.MEASUREMENT32/64, CLASS1.MEASUREZONE, CLASS2.MEASUREMENT_FLOAT or CLASS2.MEASUREMENT_STR.
* Sensor index, zone and subzone, and a calibration factor and offset, per sensor.
* A sensor that stops answering is reported with CLASS1.ERROR, and set up again when it answers.

The driver is loaded by the [VSCP daemon](https://github.com/grodansparadis/vscp), [VSCP Works](https://github.com/grodansparadis/vscp-works-qt) or any other program that uses the [VSCP Level II driver API](https://grodansparadis.github.io/vscp-doc-spec/#/./vscp_driver_interfaces).

* Driver version: ${/var/driver-name} ${/var/document-version}
* Document created: ${/var/creation-time}
* Source code: [GitHub](https://github.com/grodansparadis/vscpl2drv-rpi-veml7700)
* Manual as PDF: [vscpl2drv-rpi-veml7700.pdf](https://github.com/grodansparadis/vscpl2drv-rpi-veml7700/releases/download/docs-latest/vscpl2drv-rpi-veml7700.pdf)

## The VEML7700

The Vishay VEML7700 is an ambient light sensor with a photodiode whose response is close to the human eye's, and a 16-bit converter. It is read over I²C at the fixed address 0x10. Its gain (×2, ×1, ×1/4, ×1/8) and integration time (25 to 800 ms) set how much light one count is: from 0.0042 lx with gain ×2 and 800 ms to 2.15 lx with gain ×1/8 and 25 ms, which reaches 140 000 lx. The driver changes them by itself as the light changes (see [Automatic range](./using.md#automatic-range)). Breakout boards with the sensor, a 3.3 V regulator and pull-up resistors are easy to find.

[filename](./bottom-copyright.md ':include')
