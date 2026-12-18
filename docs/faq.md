# FAQ

## The driver does not start: "No VEML7700 found"

* Check that I²C is on: `ls /dev/i2c-*` must list devices (see [Install the driver](./install.md#turn-on-i2c)).
* Check the wiring, and that the board has power. `i2cdetect -y 1` (package i2c-tools) must show `10`.
* Run the driver with `"debug" : true` and `"console-log-level" : "debug"`: the log tells which buses were looked at.
* List the sensor in `sensors`: a listed sensor is used even if it does not answer at start.

## "Failed to open /dev/i2c-1: Permission denied"

The user that runs the driver is not in the **i2c** group:

```bash
sudo usermod -aG i2c vscp
```

Then restart the daemon (or log in again).

## "Failed to select address 0x10 on /dev/i2c-1: Device or resource busy"

A kernel driver has the sensor (an `i2c-sensor` overlay in */boot/firmware/config.txt*). Remove the overlay and reboot.

## The readings are lower than a lux meter's

The sensor sees less light than the meter: through a window, a cover, at another angle, or in the shadow of its housing. Set `factor` to the meter's reading divided by the driver's. In bright light (over 1000 lx) the [correction](./configure.md#gain-and-integration-time) may also help; check with the meter before you turn it on.

## The log says "too much light"

With `auto-range` off, the light is more than the fixed gain and integration time can count. Use a less sensitive setting, or turn `auto-range` on. With it on, it only happens above about 140 000 lx.

## Can I use two VEML7700 on one bus?

No, the VEML7700 has only the address 0x10. Use another bus for each sensor (see [Turn on I²C](./install.md#turn-on-i2c)), or an I²C multiplexer.

## Does it work with the VEML6030?

The VEML6030 has the same registers and an address pin (0x10 or 0x48). List it in `sensors` with its `address`: a listed sensor is read without checking its device id. Its lux per count can differ from the VEML7700's; calibrate with `factor`. It has not been tested.

## Does it work on other computers than the Raspberry Pi?

Yes, on any Linux computer with I²C and the i2c-dev driver, such as BeagleBone, Orange Pi or Rock Pi boards. The driver only uses */dev/i2c-N*.

## Where do I find the VSCP level II driver API specification?

[Here](https://grodansparadis.github.io/vscp-doc-spec/#/./vscp_driver_interfaces).

## Which license is used?

The driver code is released under the MIT license. The documentation is licensed under Creative Commons BY 4.0.

[filename](./bottom-copyright.md ':include')
