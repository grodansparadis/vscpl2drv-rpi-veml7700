// veml7700.h:
//
// This file is part of the VSCP (https://www.vscp.org)
//
// The MIT License (MIT)
//
// Copyright © 2000-2026 Ake Hedman and contributors, the VSCP Project
// <info@vscp.org>
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.
//
// ----------------------------------------------------------------------------
//  One Vishay VEML7700 ambient light sensor on a Linux I2C bus. Also a
//  simulated sensor for tests ("simulate:<lux>", "simulate:none"), which has
//  the chip's registers, so gain and integration time work as on the chip.
//
//  Registers (16 bits, LSB first):
//    0x00 ALS_CONF  bits 12:11 gain (00 x1, 01 x2, 10 x1/8, 11 x1/4)
//                   bits 9:6   integration time (1100 25 ms, 1000 50 ms,
//                              0000 100 ms, 0001 200 ms, 0010 400 ms,
//                              0011 800 ms)
//                   bits 5:4   interrupt persistence, bit 1 interrupt enable
//                   bit 0      shut down
//    0x03 PSM       power saving mode
//    0x04 ALS       ambient light count
//    0x05 WHITE     white channel count
//    0x07 ID        bits 7:0 device id 0x81
//
//  Resolution: 0.0042 lx per count at gain x2 and 800 ms (datasheet rev 1.8),
//  in proportion for the other settings: 140000 lx at most, at gain x1/8 and
//  25 ms.
// ----------------------------------------------------------------------------

#if !defined(VSCP_VEML7700_H__INCLUDED_)
#define VSCP_VEML7700_H__INCLUDED_

#include <stdint.h>
#include <string>

#include "i2c.h"

// Device name prefix of simulated sensors
#define VEML7700_SIMULATE "simulate:"

// The I2C address of the VEML7700
#define VEML7700_ADDRESS 0x10

// Registers
#define VEML7700_REG_ALS_CONF 0x00
#define VEML7700_REG_PSM      0x03
#define VEML7700_REG_ALS      0x04
#define VEML7700_REG_WHITE    0x05
#define VEML7700_REG_ID       0x07

// Device id (low byte of the ID register)
#define VEML7700_DEVICE_ID 0x81

// Gain codes (ALS_CONF bits 12:11)
#define VEML7700_GAIN_1   0x00
#define VEML7700_GAIN_2   0x01
#define VEML7700_GAIN_1_8 0x02
#define VEML7700_GAIN_1_4 0x03

// Integration time codes (ALS_CONF bits 9:6)
#define VEML7700_IT_25  0x0C
#define VEML7700_IT_50  0x08
#define VEML7700_IT_100 0x00
#define VEML7700_IT_200 0x01
#define VEML7700_IT_400 0x02
#define VEML7700_IT_800 0x03

// Shut down bit of ALS_CONF
#define VEML7700_SD 0x0001

// lux per count at gain x2 and 800 ms
#define VEML7700_RESOLUTION 0.0042

///////////////////////////////////////////////////////////////////////////////
// CVeml7700
//

class CVeml7700 {

public:
  CVeml7700(void);
  ~CVeml7700(void);

  /*!
    @brief Open the sensor
    @param device The I2C bus, /dev/i2c-N, or a simulated sensor
    @param address The I2C address (0x10)
    @param errmsg Set to a description of the problem if the open fails
    @return true on success
  */
  bool open(const std::string &device, uint8_t address, std::string &errmsg);

  /*!
    @brief Close the sensor (it is shut down first)
  */
  void close(void);

  /*!
    @brief Check if the sensor is open
  */
  bool isOpen(void) const { return m_bOpen; }

  /*!
    @brief Read a register
    @return true on success
  */
  bool readRegister(uint8_t reg, uint16_t &value);

  /*!
    @brief Write a register
    @return true on success
  */
  bool writeRegister(uint8_t reg, uint16_t value);

  /*!
    @brief Read the ID register and check that it is a VEML7700
    @return true if the sensor answers with the VEML7700 device id
  */
  bool probe(void);

  /*!
    @brief The ALS_CONF value that measures with a gain and integration time
  */
  static uint16_t makeConfig(uint8_t gain, uint8_t it) { return (uint16_t) (((gain & 3) << 11) | ((it & 0x0F) << 6)); }

  /*!
    @brief Read the ambient light count
    @return true on success
  */
  bool readAls(uint16_t &raw) { return readRegister(VEML7700_REG_ALS, raw); }

  /*!
    @brief Shut the sensor down (saves power)
  */
  bool shutdown(void);

  /*!
    @brief The gain of a gain code (2, 1, 0.25 or 0.125)
  */
  static double gainValue(uint8_t gain);

  /*!
    @brief The integration time of a code in ms
  */
  static int integrationTime(uint8_t it);

  /*!
    @brief The gain code of a gain value (2, 1, 0.25, 0.125)
    @return true if the value is a gain of the VEML7700
  */
  static bool gainCode(double value, uint8_t &gain);

  /*!
    @brief The integration time code of a time in ms (25-800)
    @return true if the time is one of the VEML7700
  */
  static bool integrationTimeCode(int ms, uint8_t &it);

  /*!
    @brief lux per count with a gain and integration time
  */
  static double resolution(uint8_t gain, uint8_t it);

  /*!
    @brief Non-linearity correction of a reading above 1000 lx, from the
      earlier Vishay application note
  */
  static double correct(double lux);

  /*!
    @brief The device name (bus or simulated sensor)
  */
  const std::string &getDevice(void) const { return m_device; }

  /*!
    @brief The I2C address
  */
  uint8_t getAddress(void) const { return m_address; }

private:
  std::string m_device; // Device name
  uint8_t m_address;    // I2C address
  CI2c m_i2c;           // The bus
  bool m_bOpen;         // True when open
  bool m_bSimulate;     // Simulated sensor
  bool m_bSimPresent;   // A simulated sensor answers
  double m_simLux;      // Light on a simulated sensor
  uint16_t m_simConf;   // ALS_CONF of a simulated sensor
  uint16_t m_simPsm;    // PSM of a simulated sensor
};

#endif // !defined(VSCP_VEML7700_H__INCLUDED_)
