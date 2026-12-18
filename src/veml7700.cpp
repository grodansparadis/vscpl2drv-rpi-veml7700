// veml7700.cpp:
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

#include <cmath>

#include <stdlib.h>
#include <string.h>

#include "veml7700.h"

///////////////////////////////////////////////////////////////////////////////
// Constructor
//

CVeml7700::CVeml7700(void)
{
  m_address     = VEML7700_ADDRESS;
  m_bOpen       = false;
  m_bSimulate   = false;
  m_bSimPresent = false;
  m_simLux      = 0;
  m_simConf     = VEML7700_SD;
  m_simPsm      = 0;
}

///////////////////////////////////////////////////////////////////////////////
// Destructor
//

CVeml7700::~CVeml7700(void)
{
  close();
}

///////////////////////////////////////////////////////////////////////////////
// open
//

bool
CVeml7700::open(const std::string &device, uint8_t address, std::string &errmsg)
{
  close();
  m_device  = device;
  m_address = address;

  // Simulated sensor: "simulate:<lux>" or "simulate:none" (no sensor: it
  // does not answer)
  if (0 == device.rfind(VEML7700_SIMULATE, 0)) {
    std::string what = device.substr(strlen(VEML7700_SIMULATE));
    if ("none" == what) {
      m_bSimPresent = false;
    }
    else {
      char *pend = NULL;
      double lux = strtod(what.c_str(), &pend);
      if ((NULL == pend) || (0 != *pend) || (lux < 0) || (lux > 140000)) {
        errmsg = "'" + device + "' is not a simulated sensor (simulate:<0-140000> or simulate:none)";
        return false;
      }
      m_simLux      = lux;
      m_bSimPresent = true;
    }
    m_simConf   = VEML7700_SD; // Shut down until it is set up
    m_simPsm    = 0;
    m_bSimulate = true;
    m_bOpen     = true;
    return true;
  }

  m_bSimulate = false;
  if (!m_i2c.open(device, address, errmsg)) {
    return false;
  }
  m_bOpen = true;
  return true;
}

///////////////////////////////////////////////////////////////////////////////
// close
//

void
CVeml7700::close(void)
{
  if (m_bOpen) {
    shutdown();
  }
  m_i2c.close();
  m_bOpen = false;
}

///////////////////////////////////////////////////////////////////////////////
// readRegister
//

bool
CVeml7700::readRegister(uint8_t reg, uint16_t &value)
{
  if (!m_bOpen) {
    return false;
  }

  if (m_bSimulate) {
    if (!m_bSimPresent) {
      return false;
    }
    switch (reg) {
      case VEML7700_REG_ALS_CONF:
        value = m_simConf;
        return true;
      case VEML7700_REG_PSM:
        value = m_simPsm;
        return true;
      case VEML7700_REG_ALS:
      case VEML7700_REG_WHITE: {
        if (m_simConf & VEML7700_SD) {
          value = 0;
          return true;
        }
        uint8_t gain = (m_simConf >> 11) & 3;
        uint8_t it   = (m_simConf >> 6) & 0x0F;
        double count = std::round(m_simLux / resolution(gain, it));
        value        = (count > 65535) ? 65535 : static_cast<uint16_t>(count);
        return true;
      }
      case VEML7700_REG_ID:
        value = 0xC400 | VEML7700_DEVICE_ID;
        return true;
      default:
        value = 0;
        return true;
    }
  }

  uint8_t cmd    = reg;
  uint8_t buf[2] = { 0, 0 };
  if (!m_i2c.writeRead(&cmd, 1, buf, 2)) {
    return false;
  }
  value = static_cast<uint16_t>(buf[0] | (buf[1] << 8));
  return true;
}

///////////////////////////////////////////////////////////////////////////////
// writeRegister
//

bool
CVeml7700::writeRegister(uint8_t reg, uint16_t value)
{
  if (!m_bOpen) {
    return false;
  }

  if (m_bSimulate) {
    if (!m_bSimPresent) {
      return false;
    }
    if (VEML7700_REG_ALS_CONF == reg) {
      m_simConf = value;
    }
    else if (VEML7700_REG_PSM == reg) {
      m_simPsm = value;
    }
    return true;
  }

  uint8_t buf[3] = { reg, static_cast<uint8_t>(value & 0xFF), static_cast<uint8_t>(value >> 8) };
  return m_i2c.write(buf, 3);
}

///////////////////////////////////////////////////////////////////////////////
// probe
//

bool
CVeml7700::probe(void)
{
  uint16_t id = 0;
  if (!readRegister(VEML7700_REG_ID, id)) {
    return false;
  }
  return VEML7700_DEVICE_ID == (id & 0xFF);
}

///////////////////////////////////////////////////////////////////////////////
// shutdown
//

bool
CVeml7700::shutdown(void)
{
  uint16_t conf = 0;
  if (!readRegister(VEML7700_REG_ALS_CONF, conf)) {
    return false;
  }
  return writeRegister(VEML7700_REG_ALS_CONF, conf | VEML7700_SD);
}

///////////////////////////////////////////////////////////////////////////////
// gainValue
//

double
CVeml7700::gainValue(uint8_t gain)
{
  switch (gain & 3) {
    case VEML7700_GAIN_2:
      return 2;
    case VEML7700_GAIN_1_8:
      return 0.125;
    case VEML7700_GAIN_1_4:
      return 0.25;
    default:
      return 1;
  }
}

///////////////////////////////////////////////////////////////////////////////
// integrationTime
//

int
CVeml7700::integrationTime(uint8_t it)
{
  switch (it & 0x0F) {
    case VEML7700_IT_25:
      return 25;
    case VEML7700_IT_50:
      return 50;
    case VEML7700_IT_200:
      return 200;
    case VEML7700_IT_400:
      return 400;
    case VEML7700_IT_800:
      return 800;
    default:
      return 100;
  }
}

///////////////////////////////////////////////////////////////////////////////
// gainCode
//

bool
CVeml7700::gainCode(double value, uint8_t &gain)
{
  const uint8_t codes[] = { VEML7700_GAIN_2, VEML7700_GAIN_1, VEML7700_GAIN_1_4, VEML7700_GAIN_1_8 };
  for (uint8_t code : codes) {
    if (std::fabs(gainValue(code) - value) < 1e-6) {
      gain = code;
      return true;
    }
  }
  return false;
}

///////////////////////////////////////////////////////////////////////////////
// integrationTimeCode
//

bool
CVeml7700::integrationTimeCode(int ms, uint8_t &it)
{
  const uint8_t codes[] = { VEML7700_IT_25,  VEML7700_IT_50,  VEML7700_IT_100,
                            VEML7700_IT_200, VEML7700_IT_400, VEML7700_IT_800 };
  for (uint8_t code : codes) {
    if (integrationTime(code) == ms) {
      it = code;
      return true;
    }
  }
  return false;
}

///////////////////////////////////////////////////////////////////////////////
// resolution
//

double
CVeml7700::resolution(uint8_t gain, uint8_t it)
{
  return VEML7700_RESOLUTION * (2.0 / gainValue(gain)) * (800.0 / integrationTime(it));
}

///////////////////////////////////////////////////////////////////////////////
// correct
//

double
CVeml7700::correct(double lux)
{
  return (((6.0135e-13 * lux - 9.3924e-9) * lux + 8.1488e-5) * lux + 1.0023) * lux;
}
