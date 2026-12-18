# Events and wiring

## Wiring on a Raspberry Pi

The VEML7700 is connected to the Raspberry Pi's I²C bus 1:

| VEML7700 board | Raspberry Pi pin | Signal |
|----------------|------------------|--------|
| VIN (or VCC) | 1 (3.3 V) | Power. Most boards also take 5 V, but 3.3 V keeps the bus at the Pi's level. |
| GND | 6 | Ground |
| SDA | 3 (GPIO 2) | I²C1 SDA (`/dev/i2c-1`) |
| SCL | 5 (GPIO 3) | I²C1 SCL |

The Pi has pull-up resistors on pins 3 and 5. A bare VEML7700 chip (not on a board) needs 3.3 V and a 0.1 µF capacitor at its supply pin. Keep the I²C wires short, under a metre or so; for longer runs use a bus extender.

Mount the sensor where it sees the light you want to measure, and not the light of a lamp or display next to it. A window, a cover or a diffuser in front of it takes away light: correct for that with `factor`.

## Measurement events

Every `interval` seconds the driver sends one event per sensor, with the type illuminance (25) and the unit lux (0). The class and its data depend on `vscp-class`:

| `vscp-class` | Class | Data |
|--------------|-------|------|
| 10 (default) | [CLASS1.MEASUREMENT](https://grodansparadis.github.io/vscp-doc-spec/#/./class1.measurement) | Byte 0: coding, unit and sensor index (0-7). Bytes 1-: the value as a float, a string or a normalized integer (`coding`). |
| 60 | [CLASS1.MEASUREMENT64](https://grodansparadis.github.io/vscp-doc-spec/#/./class1.measurement64) | The value as a double. |
| 65 | [CLASS1.MEASUREZONE](https://grodansparadis.github.io/vscp-doc-spec/#/./class1.measurezone) | Byte 0: index, byte 1: zone, byte 2: subzone, bytes 3-: the value as a normalized integer. |
| 70 | [CLASS1.MEASUREMENT32](https://grodansparadis.github.io/vscp-doc-spec/#/./class1.measurement32) | The value as a float. |
| 1040 | [CLASS2.MEASUREMENT_STR](https://grodansparadis.github.io/vscp-doc-spec/#/./class2.measurement_str) | Byte 0: index, byte 1: zone, byte 2: subzone, byte 3: unit, bytes 4-: the value as a string. |
| 1060 | [CLASS2.MEASUREMENT_FLOAT](https://grodansparadis.github.io/vscp-doc-spec/#/./class2.measurement_float) | Byte 0: index, byte 1: zone, byte 2: subzone, byte 3: unit, bytes 4-11: the value as a double. |

All multi-byte values are sent MSB first. CLASS1.MEASUREMENT has room for sensor index 0-7 only (the three lowest bits are used); use class 65, 1040 or 1060 for more sensors, or for zone and subzone.

### Examples

250 lx from sensor 0 as CLASS1.MEASUREMENT with float coding (the default):

```
class 10, type 25, data A0,43,7A,00,00
```

0xA0 is float coding (101), unit lux (00) and sensor index 0 (000). 0x437A0000 is 250.0.

The same as CLASS2.MEASUREMENT_FLOAT with index 3, zone 1 and subzone 2:

```
class 1060, type 25, data 03,01,02,00,40,6F,40,00,00,00,00,00
```

## Automatic range

One count of the VEML7700 is a different amount of light with each gain and integration time. With `auto-range` on (the default), the driver keeps each reading between 100 and 10 000 counts, where it is both exact and far from the top (65535). It steps through these settings, most sensitive first, the way Vishay's application note does it (the gain first, then the integration time):

| Gain | Integration time | lx per count | Most light |
|------|------------------|--------------|------------|
| 2 | 800 ms | 0.0042 | 275 lx |
| 2 | 400 ms | 0.0084 | 550 lx |
| 2 | 200 ms | 0.0168 | 1 100 lx |
| 2 | 100 ms | 0.0336 | 2 200 lx |
| 1 | 100 ms | 0.0672 | 4 400 lx |
| 1/4 | 100 ms | 0.2688 | 17 600 lx |
| 1/8 | 100 ms | 0.5376 | 35 200 lx |
| 1/8 | 50 ms | 1.0752 | 70 500 lx |
| 1/8 | 25 ms | 2.1504 | 140 900 lx |

When a count is under 100 or over 10 000, the driver goes straight to the most sensitive setting that keeps the light under 10 000 counts, waits for an integration with it, and reads again. A full count (65535) only tells that there is more light, so then the least sensitive setting is tried. A reading is sent when its count is in range, or after eight changes. So when the light changes a lot, a reading comes up to about 1.7 s late; it is not sent with the wrong range.

The first reading is made with `gain` and `integration-time` (1/8 and 100 ms: no light saturates it for long). Each sensor has its own settings.

## Error events

When a sensor stops answering (it does not acknowledge on the I²C bus), the driver sends [CLASS1.ERROR](https://grodansparadis.github.io/vscp-doc-spec/#/./class1.error), type 13 (hardware error), once:

| Byte | Content |
|------|---------|
| 0 | Sensor index |
| 1 | Zone |
| 2 | Subzone |

No reading is sent for the sensor while the error lasts. When it answers again, it is set up again (a sensor that has lost power starts shut down) and the readings start again. The driver checks the sensor's configuration register at every reading, so a sensor that lost power between two readings is set up again too. Turn the error events off with `"report-errors" : false`; the log still has the errors.

## Events to the driver

The driver acts on no events from the host.

[filename](./bottom-copyright.md ':include')
