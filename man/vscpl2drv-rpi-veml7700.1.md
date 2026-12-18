% VSCPL2DRV-RPI-VEML7700(1) VSCP Level II driver
% Åke Hedman, Grodans Paradis AB
% December 2026

# NAME

vscpl2drv-rpi-veml7700 - VSCP Level II driver for VEML7700 ambient light sensors on I2C

# SYNOPSIS

**libvscpl2drv-rpi-veml7700.so**

A VSCP Level II driver. It is loaded by the VSCP daemon (**vscpd**(8)), VSCP Works or any other program that uses the VSCP Level II driver API, and is configured with the JSON configuration file described below. The path of the configuration file is given to the driver when it is opened (**path-config** in the daemon's driver configuration).

# DESCRIPTION

The driver reads Vishay VEML7700 ambient light sensors connected to an I2C bus of a Raspberry Pi (32-bit or 64-bit) or any other Linux computer with I2C, through the kernel's i2c-dev interface (*/dev/i2c-N*). Every **interval** seconds it sends the illuminance of each sensor in lux as a VSCP measurement event (CLASS1.MEASUREMENT illuminance, type 25, by default).

With **auto-range** on, the driver picks the gain and integration time that fit the light, from gain 2 and 800 ms (0.0042 lx per count) in the dark to gain 1/8 and 25 ms (140000 lx at most) in sunlight.

With **autodetect** on, the driver looks at address 0x10 on all I2C buses (or the ones in **autodetect-devices**) when it starts and uses every sensor that answers with the VEML7700 device id. Sensors listed in **sensors** are always used, with their own index, zone, subzone, factor and offset.

A sensor that stops answering is reported once with CLASS1.ERROR hardware error (class 1, type 13) with the sensor's index, zone and subzone in data bytes 0-2.

The device **simulate:**_lux_ gives a sensor in memory that always sees _lux_ lux; **simulate:none** a missing sensor.

# CONFIGURATION

```json
{
    "debug" : false,
    "write" : false,
    "rx-filter" : "0,0,0,-,0,0,0,-",
    "max-queue-size" : 32000,
    "interval" : 10,
    "vscp-class" : 10,
    "coding" : "float",
    "index" : 0,
    "zone" : 0,
    "subzone" : 0,
    "auto-range" : true,
    "gain" : "1/8",
    "integration-time" : 100,
    "correction" : false,
    "autodetect" : true,
    "autodetect-devices" : [],
    "report-errors" : true,
    "sensors" : [
    ],
    "logging" : {
      "console-enable-log": false,
      "console-log-level" : "info",
      "console-pattern" : "[vscpl2drv-rpi-veml7700 %c] [%^%l%$] %v",
      "file-enable-log": true,
      "file-log-level" : "info",
      "file-pattern" : "[vscpl2drv-rpi-veml7700 %c] [%^%l%$] %v",
      "file-path" : "/var/log/vscp/vscpl2drv-rpi-veml7700.log",
      "file-max-size" : 5242880,
      "file-max-files" : 7
    }
}
```

**interval**
:   Seconds between the readings (at least 0.1). Default 10.

**vscp-class**
:   Class of the measurement events: 10 CLASS1.MEASUREMENT (default), 60 CLASS1.MEASUREMENT64, 65 CLASS1.MEASUREZONE, 70 CLASS1.MEASUREMENT32, 1040 CLASS2.MEASUREMENT_STR or 1060 CLASS2.MEASUREMENT_FLOAT. The type is always 25 (illuminance) and the unit lux (0).

**coding**
:   Data coding of CLASS1.MEASUREMENT: **float** (default), **string** or **normalized**.

**index**, **zone**, **subzone**
:   First sensor index, and the zone and subzone, of sensors that are found. Default 0. CLASS1.MEASUREMENT has room for sensor index 0-7.

**auto-range**
:   Pick the gain and integration time by the light. Default true.

**gain**, **integration-time**
:   Gain (2, 1, "1/4" or "1/8") and integration time in ms (25, 50, 100, 200, 400 or 800). With **auto-range** they are the first settings; without it they are always used. Default "1/8" and 100.

**correction**
:   Apply the non-linearity correction of the earlier Vishay application note to readings above 1000 lx. Default false.

**autodetect**
:   Look for sensors when the driver starts. Default true.

**autodetect-devices**
:   The buses to look at. Empty (default): all */dev/i2c-\**.

**report-errors**
:   Send CLASS1.ERROR when a sensor stops answering. Default true.

**sensors**
:   Sensors that are always used. Each has **device** (the bus), and optionally **address** (default 0x10), **name**, **index**, **zone**, **subzone**, **factor** (the reading is multiplied by it), **offset** (lux added) and **enable**.

**debug**
:   Log every reading and range change. Default false.

**rx-filter**, **max-queue-size**, **write**
:   As for all VSCP Level II drivers. The driver does not act on events from the host.

**logging**
:   Console and rotating file logging: **console-enable-log**, **console-log-level**, **console-pattern**, **file-enable-log**, **file-log-level**, **file-pattern**, **file-path**, **file-max-size**, **file-max-files**. Levels: off, critical, error, warn, info, debug, trace.

# EXAMPLES

A sensor on the Raspberry Pi's I2C bus 1, reported every minute as CLASS2.MEASUREMENT_FLOAT in zone 2:

    "interval" : 60, "vscp-class" : 1060, "autodetect" : false,
    "sensors" : [ { "device" : "/dev/i2c-1", "name" : "garden", "zone" : 2 } ]

# FILES

*/var/lib/vscp/drivers/level2/libvscpl2drv-rpi-veml7700.so*
:   The driver.

*/usr/local/share/vscpl2drv-rpi-veml7700/veml7700.json*
:   Sample configuration.

*/dev/i2c-1*
:   The I2C bus on pins 3 (SDA) and 5 (SCL) of a Raspberry Pi (enable I2C with **raspi-config**).

# SEE ALSO

**vscpd**(8), **vscpl2drv-rpi-bh1750**(1), **vscpl2drv-rpimax6675**(1)

The source code and the full documentation: <https://github.com/grodansparadis/vscpl2drv-rpi-veml7700> and <https://grodansparadis.github.io/vscpl2drv-rpi-veml7700>

The VSCP specification: <https://grodansparadis.github.io/vscp-doc-spec>

# COPYRIGHT

Copyright 2000-2026 Åke Hedman, Grodans Paradis AB. See the LICENSE file of the driver.
