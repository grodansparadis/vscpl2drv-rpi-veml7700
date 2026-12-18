# Configure the driver

The driver is configured with a JSON file, or a JSON string given to the driver in place of the path to the file. Sample files are in the *resources/* folder of the repository, and */usr/local/share/vscpl2drv-rpi-veml7700/veml7700.json* is installed with the driver.

## Adding the driver to the VSCP daemon

Add the driver to the level II driver section of the VSCP daemon configuration file (default */etc/vscp/vscpd.json*):

```json
"drivers" : {
  "level2" : [
    {
      "enable" : true,
      "name" : "light",
      "path-driver" : "/var/lib/vscp/drivers/level2/libvscpl2drv-rpi-veml7700.so",
      "path-config" : "/etc/vscp/veml7700.json",
      "guid" : "FF:FF:FF:FF:FF:FF:FF:FC:88:99:AA:BB:CC:DD:EE:02"
    }
  ]
}
```

| Option | Description |
|--------|-------------|
| `enable` | The driver is loaded if `true`. |
| `name` | A name of your choice for the driver instance. |
| `path-driver` | Path to the driver. |
| `path-config` | Path to the driver configuration file (described below). |
| `guid` | GUID of the driver instance. All measurement events carry it. |

## The configuration file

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

### Readings

| Option | Default | Description |
|--------|---------|-------------|
| `interval` | 10 | Seconds between the readings. Decimals are allowed; the least is 0.1. |
| `vscp-class` | 10 | Class of the measurement events, see [Events](./using.md#measurement-events). |
| `coding` | `"float"` | Data coding of CLASS1.MEASUREMENT: `"float"`, `"string"` or `"normalized"`. |
| `report-errors` | true | Send [CLASS1.ERROR](./using.md#error-events) when a sensor stops answering. |

The illuminance is always sent in lux, the standard unit (0) of illuminance.

### Gain and integration time

| Option | Default | Description |
|--------|---------|-------------|
| `auto-range` | true | Pick the gain and integration time by the light, see [Automatic range](./using.md#automatic-range). |
| `gain` | `"1/8"` | Gain: `2`, `1`, `"1/4"` or `"1/8"` (also `0.25` and `0.125`). |
| `integration-time` | 100 | Integration time in ms: 25, 50, 100, 200, 400 or 800. |
| `correction` | false | Apply the non-linearity correction to readings above 1000 lx (below). |

With `auto-range` on, `gain` and `integration-time` are the settings of the first reading; the driver then changes them as the light changes. With it off they are always used: a reading at most 65535 counts, so for example gain 2 and 800 ms reach 275 lx and gain 1/8 and 25 ms 140 000 lx. A full count is logged as a warning.

**Correction.** An earlier Vishay application note gave a polynomial to correct the sensor's non-linearity above 1000 lx (lux = 6.0135·10⁻¹³x⁴ − 9.3924·10⁻⁹x³ + 8.1488·10⁻⁵x² + 1.0023x), and several libraries apply it. The current datasheet (revision 1.8) and application note do not have it, so it is off by default. Compare with a lux meter in bright light before you turn it on: it raises a reading of 10 000 lx to about 14 800 lx.

### Finding the sensors

| Option | Default | Description |
|--------|---------|-------------|
| `autodetect` | true | Look for sensors when the driver starts. |
| `autodetect-devices` | `[]` | The I²C buses to look at. Empty: all `/dev/i2c-*`. |
| `index` | 0 | Sensor index of the first sensor found. The next ones get the next free indexes. |
| `zone`, `subzone` | 0 | Zone and subzone of the sensors found. |

Autodetection reads the ID register at address 0x10 of each bus; a VEML7700 answers with the device id 0x81. The sensors are found in bus number order, so `/dev/i2c-1` gets `index`, the next bus with a sensor the next index and so on. The log tells which bus got which index.

### Sensors

Sensors listed in `sensors` are always used, also when autodetection is off, and keep their settings:

```json
"sensors" : [
  { "device" : "/dev/i2c-1", "name" : "living room", "index" : 0, "zone" : 1, "subzone" : 0 },
  { "device" : "/dev/i2c-3", "name" : "garden", "index" : 1, "zone" : 2, "subzone" : 0, "factor" : 1.1 }
]
```

| Option | Default | Description |
|--------|---------|-------------|
| `device` | (required) | The I²C bus, `/dev/i2c-N`. |
| `address` | 0x10 | The I²C address, as a number (16) or a string (`"0x10"`). The VEML7700 is always at 0x10. |
| `name` | the bus | Name in the log. |
| `index` | `index` | Sensor index of the events. |
| `zone`, `subzone` | `zone`, `subzone` | Zone and subzone of the events. |
| `factor` | 1 | The reading is multiplied by this, to calibrate the sensor (for example behind a window or a diffuser). |
| `offset` | 0 | Lux added to the reading after the factor. |
| `enable` | true | Set to false to leave the sensor out. |

A listed sensor that does not answer is still used: the driver reports it with CLASS1.ERROR and starts sending its readings when it answers. Autodetection skips the buses listed in `sensors`. The driver does not start if no sensor is listed and none is found.

### Simulated sensors

For tests without hardware, a device can be `simulate:<lux>` (a sensor that always sees that much light; it has the sensor's registers, so gain, integration time and the automatic range work as with a real sensor) or `simulate:none` (a missing sensor).

### General

| Option | Default | Description |
|--------|---------|-------------|
| `debug` | false | Log every reading and every change of gain and integration time. |
| `write` | false | Not used: the driver has no settings that can be changed remotely. |
| `rx-filter` | all | Filter for the events from the host. The driver does not act on them. |
| `max-queue-size` | 32000 | Maximum number of events in the queues. |

### Logging

| Option | Description |
|--------|-------------|
| `console-enable-log` | Log to the console. |
| `console-log-level` | off, critical, error, warn, info, debug or trace. |
| `console-pattern` | [spdlog pattern](https://github.com/gabime/spdlog/wiki/3.-Custom-formatting). |
| `file-enable-log` | Log to a file. |
| `file-log-level` | off, critical, error, warn, info, debug or trace. |
| `file-pattern` | spdlog pattern. |
| `file-path` | The log file. The user that runs the driver must be allowed to write it. |
| `file-max-size` | Size in bytes at which the file is rotated. |
| `file-max-files` | Number of rotated files kept. |

[filename](./bottom-copyright.md ':include')
