// rpi-veml7700.cpp:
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
//  The main driver class of the VEML7700 driver. It finds the VEML7700
//  sensors, reads them at the configured interval with the gain and
//  integration time that fit the light, and sends the illuminance to the host
//  as measurement events.
// ----------------------------------------------------------------------------

#include <fstream>
#include <chrono>
#include <cmath>
#include <set>
#include <thread>
#include <iostream>
#include <string>

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include <sys/stat.h>
#include <sys/types.h>
#include <glob.h>
#include <unistd.h>

#include <vscp.h>
#include <vscphelper.h>

#include "spdlog/async.h"
#include "spdlog/sinks/rotating_file_sink.h"
#include "spdlog/sinks/stdout_color_sinks.h"

#include "rpi-veml7700.h"

// Read an optional value from the configuration. A value of the wrong type or
// out of range is logged and the default is kept.
template<typename T>
static void
readConfigValue(const json &j, const char *name, T &value)
{
  if (!j.contains(name)) {
    return;
  }
  try {
    value = j[name].get<T>();
  }
  catch (const std::exception &ex) {
    spdlog::error("ReadConfig: Failed to read '{}' Error='{}'", name, ex.what());
  }
}

// Read a byte (0-255) from the configuration
static void
readConfigByte(const json &j, const char *name, uint8_t &value)
{
  int v = value;
  readConfigValue(j, name, v);
  if ((v < 0) || (v > 255)) {
    spdlog::error("ReadConfig: '{}' must be 0-255, is {}. {} is used.", name, v, value);
    return;
  }
  value = static_cast<uint8_t>(v);
}

// Read an I2C address: a number (16) or a string ("0x10", "16")
static void
readConfigAddress(const json &j, const char *name, uint8_t &value)
{
  if (!j.contains(name)) {
    return;
  }
  long v = -1;
  if (j[name].is_number_integer()) {
    v = j[name].get<long>();
  }
  else if (j[name].is_string()) {
    std::string str = j[name].get<std::string>();
    char *pend      = NULL;
    v               = strtol(str.c_str(), &pend, 0);
    if ((NULL == pend) || (0 != *pend) || str.empty()) {
      v = -1;
    }
  }
  if ((v < 0x03) || (v > 0x77)) {
    spdlog::error("ReadConfig: '{}' must be an I2C address (0x03-0x77). 0x{:02X} is used.", name, value);
    return;
  }
  value = static_cast<uint8_t>(v);
}

// Read a gain: 2, 1, 0.25, 0.125 or the strings "2", "1", "1/4", "1/8"
static void
readConfigGain(const json &j, const char *name, uint8_t &gain)
{
  if (!j.contains(name)) {
    return;
  }
  double v = -1;
  if (j[name].is_number()) {
    v = j[name].get<double>();
  }
  else if (j[name].is_string()) {
    std::string str = j[name].get<std::string>();
    if ("1/4" == str) {
      v = 0.25;
    }
    else if ("1/8" == str) {
      v = 0.125;
    }
    else {
      v = atof(str.c_str());
    }
  }
  if (!CVeml7700::gainCode(v, gain)) {
    spdlog::error("ReadConfig: '{}' must be 2, 1, \"1/4\" or \"1/8\". {} is used.", name, CVeml7700::gainValue(gain));
  }
}

// Read an integration time in ms: 25, 50, 100, 200, 400 or 800
static void
readConfigIntegrationTime(const json &j, const char *name, uint8_t &it)
{
  int ms = CVeml7700::integrationTime(it);
  readConfigValue(j, name, ms);
  if (!CVeml7700::integrationTimeCode(ms, it)) {
    spdlog::error("ReadConfig: '{}' must be 25, 50, 100, 200, 400 or 800 (ms). {} is used.",
                  name,
                  CVeml7700::integrationTime(it));
  }
}

// The gain and integration time steps of the automatic range, most sensitive
// first (as in the Vishay application note: the gain is raised first, then
// the integration time)
static const struct {
  uint8_t gain;
  uint8_t it;
} g_ranges[] = {
  { VEML7700_GAIN_2, VEML7700_IT_800 },   { VEML7700_GAIN_2, VEML7700_IT_400 },  { VEML7700_GAIN_2, VEML7700_IT_200 },
  { VEML7700_GAIN_2, VEML7700_IT_100 },   { VEML7700_GAIN_1, VEML7700_IT_100 },  { VEML7700_GAIN_1_4, VEML7700_IT_100 },
  { VEML7700_GAIN_1_8, VEML7700_IT_100 }, { VEML7700_GAIN_1_8, VEML7700_IT_50 }, { VEML7700_GAIN_1_8, VEML7700_IT_25 },
};

// Time until a count with new settings is there: the integration that is
// running when they are written, then one with the new settings
static std::chrono::milliseconds
settleTime(uint8_t oldIt, uint8_t newIt)
{
  return std::chrono::milliseconds(CVeml7700::integrationTime(oldIt) + CVeml7700::integrationTime(newIt) + 10);
}

// The driver's logger is the default spdlog logger of the library. When an
// instance is closed it is replaced by one without sinks, so a later
// instance in the same process (a driver restart, a failed open followed by
// a new one) can log and set up its own. spdlog::shutdown() is not used: it
// would destroy the thread pool another instance may still use.
static void
releaseLogger(void)
{
  spdlog::drop("logger");
  spdlog::drop("vscpl2drv-rpi-veml7700-idle");
  spdlog::set_default_logger(std::make_shared<spdlog::logger>("vscpl2drv-rpi-veml7700-idle"));
}

// Forward declaration of worker thread
void *
workerThread(void *pData);

////////////////////////////////////////////////////////////////////////////////
// Constructor
//

CVeml7700Drv::CVeml7700Drv(void)
{
  m_bQuit = false;

  vscp_clearVSCPFilter(&m_rxfilter); // Accept all events

  m_workerThread = 0;
  m_bDebug       = false;
  m_bWriteEnable = false;
  m_maxQueueSize = MAX_ITEMS_IN_QUEUE;

  // Initialise semaphores
  sem_init(&m_semSendQueue, 0, 0);
  sem_init(&m_semReceiveQueue, 0, 0);

  // Initialise mutexes
  pthread_mutex_init(&m_mutexSendQueue, NULL);
  pthread_mutex_init(&m_mutexReceiveQueue, NULL);

  // Setting up logging defaults
  m_bConsoleLogEnable = true;
  m_consoleLogLevel   = spdlog::level::info;
  m_consoleLogPattern = "[vscpl2drv-rpi-veml7700: %c] [%^%l%$] %v";

  m_bEnableFileLog   = false;
  m_fileLogLevel     = spdlog::level::info;
  m_fileLogPattern   = "[vscpl2drv-rpi-veml7700: %c] [%^%l%$] %v";
  m_path_to_log_file = "/tmp/vscpl2drv-rpi-veml7700.log";
  m_max_log_size     = 5242880; // 5 MB
  m_max_log_files    = 7;

  // Init logging pool
  if (nullptr == spdlog::thread_pool()) {
    spdlog::init_thread_pool(8192, 1);
  }

  // Flush log every five seconds
  spdlog::flush_every(std::chrono::seconds(5));

  ////////////////////////////////////////////////////////
  //      Log files are configured in doLoadConfig      //
  ////////////////////////////////////////////////////////

  // Light sensor defaults
  m_interval      = 10;
  m_vscpClass     = VSCP_CLASS1_MEASUREMENT;
  m_coding        = measurementCoding::FLOAT;
  m_index         = 0;
  m_zone          = 0;
  m_subzone       = 0;
  m_bAutoRange    = true;
  m_gain          = VEML7700_GAIN_1_8;
  m_it            = VEML7700_IT_100;
  m_bCorrection   = false;
  m_bAutodetect   = true;
  m_bReportErrors = true;
  m_j_sensors     = json::array();
}

////////////////////////////////////////////////////////////////////////////////
// Destructor
//

CVeml7700Drv::~CVeml7700Drv(void)
{
  close();

  sem_destroy(&m_semSendQueue);
  sem_destroy(&m_semReceiveQueue);

  pthread_mutex_destroy(&m_mutexSendQueue);
  pthread_mutex_destroy(&m_mutexReceiveQueue);

  // Clear send queue
  while (!m_sendQueue.empty()) {
    vscpEvent *pEvent = m_sendQueue.front();
    m_sendQueue.pop_front();
    vscp_deleteEvent_v2(&pEvent);
  }

  // Clear receive queue
  while (!m_receiveQueue.empty()) {
    vscpEvent *pEvent = m_receiveQueue.front();
    m_receiveQueue.pop_front();
    vscp_deleteEvent_v2(&pEvent);
  }
}

////////////////////////////////////////////////////////////////////////////////
// open
//

int
CVeml7700Drv::open(std::string &path, const uint8_t *pguid)
{
  int rv;

  // Must have a valid GUID
  if (NULL == pguid) {
    return VSCP_ERROR_PARAMETER;
  }

  // Set GUID
  m_guid.getFromArray(pguid);

  // Save path for config file
  m_path = path;

  // Read configuration file
  if (VSCP_ERROR_SUCCESS != (rv = doLoadConfig(path))) {
    spdlog::error("[vscpl2drv-rpi-veml7700] Failed to load configuration file.");
    return rv;
  }

  // Open the converters
  if (0 == openSensors()) {
    spdlog::critical("[vscpl2drv-rpi-veml7700] No VEML7700 found. Check the wiring, that I2C is enabled and the "
                     "'sensors' and 'autodetect' settings.");
    closeSensors();
    releaseLogger();
    return VSCP_ERROR_INIT_FAIL;
  }

  // Start the worker thread
  if (VSCP_ERROR_SUCCESS != start()) {
    spdlog::critical("[vscpl2drv-rpi-veml7700] Failed to start driver.");
    closeSensors();
    releaseLogger();
    return VSCP_ERROR_INIT_FAIL;
  }

  // Everything is OK
  m_bQuit = false;

  return VSCP_ERROR_SUCCESS;
}

////////////////////////////////////////////////////////////////////////////////
// close
//

int
CVeml7700Drv::close(void)
{
  // Do nothing if already terminated
  if (m_bQuit) {
    releaseLogger();
    return VSCP_ERROR_SUCCESS;
  }

  // Stop the worker thread
  stop();

  closeSensors();

  releaseLogger();

  return VSCP_ERROR_SUCCESS;
}

///////////////////////////////////////////////////////////////////////////////
// doLoadConfig
//

int
CVeml7700Drv::doLoadConfig(std::string &path)
{
  // Take away possible whitespace
  vscp_trim(path);

  // If first character of path is "{" we expect path to be a JSON
  // configuration string for us to parse
  if ('{' == path.at(0)) {
    spdlog::info("Configuration appears to be a JSON string.");
    try {
      m_j_config = json::parse(path);
    }
    catch (json::parse_error) {
      spdlog::critical("Failed to parse JSON configuration.");
      return VSCP_ERROR_PARSING;
    }
    catch (std::exception &e) {
      spdlog::critical("Failed to parse configuration. Exception='{}'", e.what());
      return VSCP_ERROR_PARSING;
    }
    catch (...) {
      spdlog::critical("Failed to parse configuration due to unknown error.");
      return VSCP_ERROR_PARSING;
    }
  }
  // If path is a file read it
  else if (vscp_fileExists(path)) {
    spdlog::info("Configuration appears to be a file.");
    try {
      std::ifstream in(path, std::ifstream::in);
      in >> m_j_config;
    }
    catch (json::parse_error) {
      spdlog::critical("Failed to parse JSON configuration.");
      return VSCP_ERROR_PARSING;
    }
    catch (std::exception &e) {
      spdlog::critical("Failed to parse configuration. Exception='{}'", e.what());
      return VSCP_ERROR_PARSING;
    }
    catch (...) {
      spdlog::critical("Failed to parse configuration due to unknown error.");
      return VSCP_ERROR_PARSING;
    }
  }
  else {
    // Configuration file does not exist
    return VSCP_ERROR_PARAMETER;
  }

  // Enable extra debug output
  if (m_j_config.contains("debug")) {
    try {
      m_bDebug = m_j_config["debug"].get<bool>();
    }
    catch (const std::exception &ex) {
      spdlog::error("ReadConfig: Failed to read 'debug' Error='{0}'", ex.what());
    }
    catch (...) {
      spdlog::error("ReadConfig: Failed to read 'debug' due to unknown error.");
    }
  }
  else {
    spdlog::warn("ReadConfig: Failed to read 'debug' Defaults will be used.");
  }

  // write
  if (m_j_config.contains("write")) {
    try {
      m_bWriteEnable = m_j_config["write"].get<bool>();
    }
    catch (const std::exception &ex) {
      spdlog::error("ReadConfig: Failed to read 'write' Error='{0}'", ex.what());
    }
    catch (...) {
      spdlog::error("ReadConfig: Failed to read 'write' due to unknown error.");
    }
  }
  else {
    spdlog::warn("ReadConfig: Failed to read 'write' Defaults will be used.");
  }

  // Receive filter
  if (m_j_config.contains("rx-filter")) {
    try {
      std::string filter = m_j_config["rx-filter"].get<std::string>();
      if (!vscp_readFilterFromString(&m_rxfilter, filter.c_str())) {
        spdlog::error("ReadConfig: Failed to parse 'rx-filter' filter='{}'", filter);
      }
    }
    catch (const std::exception &ex) {
      spdlog::error("ReadConfig: Failed to read 'rx-filter' Error='{}'", ex.what());
    }
    catch (...) {
      spdlog::error("ReadConfig: Failed to read 'rx-filter' due to unknown error.");
    }
  }
  else {
    spdlog::warn("ReadConfig: Failed to read 'rx-filter' Defaults will be used.");
  }

  // Max queue size
  if (m_j_config.contains("max-queue-size")) {
    try {
      m_maxQueueSize = m_j_config["max-queue-size"].get<uint16_t>();
    }
    catch (const std::exception &ex) {
      spdlog::error("ReadConfig: Failed to read 'max-queue-size' Error='{}'", ex.what());
    }
    catch (...) {
      spdlog::error("ReadConfig: Failed to read 'max-queue-size' due to unknown error.");
    }
  }

  // Measurement interval in seconds
  readConfigValue(m_j_config, "interval", m_interval);
  if (m_interval < VEML7700_MIN_INTERVAL) {
    spdlog::error("ReadConfig: 'interval' must be at least {} s.", VEML7700_MIN_INTERVAL);
    m_interval = VEML7700_MIN_INTERVAL;
  }

  // Class of the measurement events
  int vscpClass = m_vscpClass;
  readConfigValue(m_j_config, "vscp-class", vscpClass);
  switch (vscpClass) {
    case VSCP_CLASS1_MEASUREMENT:
    case VSCP_CLASS1_MEASUREMENT64:
    case VSCP_CLASS1_MEASUREZONE:
    case VSCP_CLASS1_MEASUREMENT32:
    case VSCP_CLASS2_MEASUREMENT_STR:
    case VSCP_CLASS2_MEASUREMENT_FLOAT:
      m_vscpClass = static_cast<uint16_t>(vscpClass);
      break;
    default:
      spdlog::error("ReadConfig: 'vscp-class' {} is not supported (10, 60, 65, 70, 1040 or 1060). 10 is used.",
                    vscpClass);
      m_vscpClass = VSCP_CLASS1_MEASUREMENT;
      break;
  }

  // Data coding of CLASS1.MEASUREMENT
  std::string coding = "float";
  readConfigValue(m_j_config, "coding", coding);
  vscp_makeLower(coding);
  if ("float" == coding) {
    m_coding = measurementCoding::FLOAT;
  }
  else if ("string" == coding) {
    m_coding = measurementCoding::STRING;
  }
  else if ("normalized" == coding) {
    m_coding = measurementCoding::NORMALIZED;
  }
  else {
    spdlog::error("ReadConfig: 'coding' must be float, string or normalized. float is used.");
    m_coding = measurementCoding::FLOAT;
  }

  readConfigByte(m_j_config, "index", m_index);
  readConfigByte(m_j_config, "zone", m_zone);
  readConfigByte(m_j_config, "subzone", m_subzone);
  readConfigValue(m_j_config, "auto-range", m_bAutoRange);
  readConfigGain(m_j_config, "gain", m_gain);
  readConfigIntegrationTime(m_j_config, "integration-time", m_it);
  readConfigValue(m_j_config, "correction", m_bCorrection);
  readConfigValue(m_j_config, "autodetect", m_bAutodetect);
  readConfigValue(m_j_config, "autodetect-devices", m_autodetectDevices);
  readConfigValue(m_j_config, "report-errors", m_bReportErrors);

  if (m_j_config.contains("sensors")) {
    if (m_j_config["sensors"].is_array()) {
      m_j_sensors = m_j_config["sensors"];
    }
    else {
      spdlog::error("ReadConfig: 'sensors' must be a list.");
    }
  }

  ///////////////////////////////////////////////////////////////////////////
  //                             Logging
  ///////////////////////////////////////////////////////////////////////////

  if (m_j_config.contains("logging") && m_j_config["logging"].is_object()) {

    json j = m_j_config["logging"];

    // Logging: file-enable-log
    if (j.contains("file-enable-log")) {
      try {
        m_bEnableFileLog = j["file-enable-log"].get<bool>();
      }
      catch (const std::exception &ex) {
        spdlog::error("ReadConfig: Failed to read 'file-enable-log' Error='{}'", ex.what());
      }
      catch (...) {
        spdlog::error("ReadConfig: Failed to read 'file-enable-log' due to unknown error.");
      }
    }

    // Logging: file-log-level
    if (j.contains("file-log-level")) {
      std::string str;
      try {
        str = j["file-log-level"].get<std::string>();
      }
      catch (const std::exception &ex) {
        spdlog::error("ReadConfig: Failed to read 'file-log-level' Error='{0}'", ex.what());
      }
      catch (...) {
        spdlog::error("ReadConfig: Failed to read 'file-log-level' due to unknown error.");
      }
      vscp_makeLower(str);
      if (std::string::npos != str.find("off")) {
        m_fileLogLevel = spdlog::level::off;
      }
      else if (std::string::npos != str.find("critical")) {
        m_fileLogLevel = spdlog::level::critical;
      }
      else if (std::string::npos != str.find("err")) {
        m_fileLogLevel = spdlog::level::err;
      }
      else if (std::string::npos != str.find("warn")) {
        m_fileLogLevel = spdlog::level::warn;
      }
      else if (std::string::npos != str.find("info")) {
        m_fileLogLevel = spdlog::level::info;
      }
      else if (std::string::npos != str.find("debug")) {
        m_fileLogLevel = spdlog::level::debug;
      }
      else if (std::string::npos != str.find("trace")) {
        m_fileLogLevel = spdlog::level::trace;
      }
      else {
        spdlog::error("ReadConfig: LOGGING 'file-log-level' has invalid value [{}]. Default value used.", str);
      }
    }

    // Logging: file-pattern
    if (j.contains("file-pattern")) {
      try {
        m_fileLogPattern = j["file-pattern"].get<std::string>();
      }
      catch (const std::exception &ex) {
        spdlog::error("ReadConfig: Failed to read 'file-pattern' Error='{}'", ex.what());
      }
      catch (...) {
        spdlog::error("ReadConfig: Failed to read 'file-pattern' due to unknown error.");
      }
    }

    // Logging: file-path
    if (j.contains("file-path")) {
      try {
        m_path_to_log_file = j["file-path"].get<std::string>();
      }
      catch (const std::exception &ex) {
        spdlog::error("ReadConfig: Failed to read 'file-path' Error='{}'", ex.what());
      }
      catch (...) {
        spdlog::error("ReadConfig: Failed to read 'file-path' due to unknown error.");
      }
    }

    // Logging: file-max-size
    if (j.contains("file-max-size")) {
      try {
        m_max_log_size = j["file-max-size"].get<uint32_t>();
      }
      catch (const std::exception &ex) {
        spdlog::error("ReadConfig: Failed to read 'file-max-size' Error='{}'", ex.what());
      }
      catch (...) {
        spdlog::error("ReadConfig: Failed to read 'file-max-size' due to unknown error.");
      }
    }

    // Logging: file-max-files
    if (j.contains("file-max-files")) {
      try {
        m_max_log_files = j["file-max-files"].get<uint16_t>();
      }
      catch (const std::exception &ex) {
        spdlog::error("ReadConfig: Failed to read 'file-max-files' Error='{}'", ex.what());
      }
      catch (...) {
        spdlog::error("ReadConfig: Failed to read 'file-max-files' due to unknown error.");
      }
    }

    // Logging: console-enable-log
    if (j.contains("console-enable-log")) {
      try {
        m_bConsoleLogEnable = j["console-enable-log"].get<bool>();
      }
      catch (const std::exception &ex) {
        spdlog::error("ReadConfig: Failed to read 'console-enable-log' Error='{}'", ex.what());
      }
      catch (...) {
        spdlog::error("ReadConfig: Failed to read 'console-enable-log' due to unknown error.");
      }
    }

    // Logging: console-log-level
    if (j.contains("console-log-level")) {
      std::string str;
      try {
        str = j["console-log-level"].get<std::string>();
      }
      catch (const std::exception &ex) {
        spdlog::error("ReadConfig: Failed to read 'console-log-level' Error='{0}'", ex.what());
      }
      catch (...) {
        spdlog::error("ReadConfig: Failed to read 'console-log-level' due to unknown error.");
      }
      vscp_makeLower(str);
      if (std::string::npos != str.find("off")) {
        m_consoleLogLevel = spdlog::level::off;
      }
      else if (std::string::npos != str.find("critical")) {
        m_consoleLogLevel = spdlog::level::critical;
      }
      else if (std::string::npos != str.find("err")) {
        m_consoleLogLevel = spdlog::level::err;
      }
      else if (std::string::npos != str.find("warn")) {
        m_consoleLogLevel = spdlog::level::warn;
      }
      else if (std::string::npos != str.find("info")) {
        m_consoleLogLevel = spdlog::level::info;
      }
      else if (std::string::npos != str.find("debug")) {
        m_consoleLogLevel = spdlog::level::debug;
      }
      else if (std::string::npos != str.find("trace")) {
        m_consoleLogLevel = spdlog::level::trace;
      }
      else {
        spdlog::error("ReadConfig: LOGGING 'console-log-level' has invalid value [{}]. Default value used.", str);
      }
    }

    // Logging: console-pattern
    if (j.contains("console-pattern")) {
      try {
        m_consoleLogPattern = j["console-pattern"].get<std::string>();
      }
      catch (const std::exception &ex) {
        spdlog::error("ReadConfig: Failed to read 'console-pattern' Error='{}'", ex.what());
      }
      catch (...) {
        spdlog::error("ReadConfig: Failed to read 'console-pattern' due to unknown error.");
      }
    }

  } // Logging
  else {
    spdlog::info("ReadConfig: No logging has been setup.");
  }

  ///////////////////////////////////////////////////////////////////////////
  //                          Setup logger
  ///////////////////////////////////////////////////////////////////////////

  // Console log
  auto console_sink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();

  if (m_bConsoleLogEnable) {
    console_sink->set_level(m_consoleLogLevel);
    console_sink->set_pattern(m_consoleLogPattern);
  }
  else {
    // If disabled set to off
    console_sink->set_level(spdlog::level::off);
  }

  std::vector<spdlog::sink_ptr> sinks{ console_sink };

  // The file log, if it is enabled. A log file that cannot be opened must not
  // stop the driver (spdlog throws): it then logs to the console only.
  std::string fileLogError;
  if (m_bEnableFileLog) {
    try {
      auto rotating_file_sink = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(m_path_to_log_file.c_str(), m_max_log_size, m_max_log_files);
      rotating_file_sink->set_level(m_fileLogLevel);
      rotating_file_sink->set_pattern(m_fileLogPattern);
      sinks.push_back(rotating_file_sink);
    }
    catch (const std::exception &ex) {
      fileLogError = ex.what();
    }
  }
  auto logger = std::make_shared<spdlog::async_logger>("logger",
                                                       sinks.begin(),
                                                       sinks.end(),
                                                       spdlog::thread_pool(),
                                                       spdlog::async_overflow_policy::block);
  // The sinks have the levels: the logger passes everything to them
  logger->set_level(spdlog::level::trace);
  spdlog::drop("logger"); // From an earlier configuration of this or another instance
  spdlog::register_logger(logger);
  spdlog::set_default_logger(logger);

  if (!fileLogError.empty()) {
    // Shown on the console even when the console log is off
    fprintf(stderr, "[vscpl2drv-rpi-veml7700] No log file: %s\n", fileLogError.c_str());
    spdlog::error("No log file: {}", fileLogError);
  }

  spdlog::debug("Read configuration.");

  return VSCP_ERROR_SUCCESS;
}

///////////////////////////////////////////////////////////////////////////////
// doSaveConfig
//

int
CVeml7700Drv::doSaveConfig(void)
{
  // The driver has no settings that can be changed remotely
  return VSCP_ERROR_SUCCESS;
}

////////////////////////////////////////////////////////////////////////////////
// start
//

int
CVeml7700Drv::start(void)
{
  spdlog::debug("[vscpl2drv-rpi-veml7700] Starting worker thread...");

  m_bQuit = false;

  if (pthread_create(&m_workerThread, NULL, workerThread, this)) {
    spdlog::error("[vscpl2drv-rpi-veml7700] Unable to start the worker thread.");
    return VSCP_ERROR_ERROR;
  }

  return VSCP_ERROR_SUCCESS;
}

////////////////////////////////////////////////////////////////////////////////
// stop
//

int
CVeml7700Drv::stop(void)
{
  // Tell the thread it's time to quit
  m_bQuit = true;

  spdlog::debug("[vscpl2drv-rpi-veml7700] Terminating worker thread.");

  // Wait for thread to finish and clean up
  if (!m_workerThread) { // Check if thread was created
    // Not started
    return VSCP_ERROR_SUCCESS;
  }
  pthread_join(m_workerThread, NULL);
  m_workerThread = 0; // Reset thread ID

  spdlog::debug("[vscpl2drv-rpi-veml7700] Terminated worker thread.");

  return VSCP_ERROR_SUCCESS;
}

///////////////////////////////////////////////////////////////////////////////
// restart
//

int
CVeml7700Drv::restart(void)
{
  if (VSCP_ERROR_SUCCESS != stop()) {
    spdlog::warn("[vscpl2drv-rpi-veml7700] Failed to stop driver.");
  }

  if (VSCP_ERROR_SUCCESS != start()) {
    spdlog::warn("[vscpl2drv-rpi-veml7700] Failed to start driver.");
  }

  return VSCP_ERROR_SUCCESS;
}

////////////////////////////////////////////////////////////////////
// addEvent2SendQueue
//
//  Add event to send queue (host --> driver --> device)
//

int
CVeml7700Drv::addEvent2SendQueue(const vscpEvent *pEvent)
{
  pthread_mutex_lock(&m_mutexSendQueue);
  if (m_maxQueueSize && (m_sendQueue.size() >= m_maxQueueSize)) {
    pthread_mutex_unlock(&m_mutexSendQueue);
    spdlog::warn("[vscpl2drv-rpi-veml7700] Send queue full, dropping event.");
    return VSCP_ERROR_FIFO_FULL;
  }
  m_sendQueue.push_back((vscpEvent *) pEvent);
  sem_post(&m_semSendQueue);
  pthread_mutex_unlock(&m_mutexSendQueue);
  return VSCP_ERROR_SUCCESS;
}

//////////////////////////////////////////////////////////////////////
// addEvent2ReceiveQueue
//
//  Add event to receive queue (device --> driver --> host)
//

int
CVeml7700Drv::addEvent2ReceiveQueue(const vscpEvent *pEvent)
{
  pthread_mutex_lock(&m_mutexReceiveQueue);
  if (m_maxQueueSize && (m_receiveQueue.size() >= m_maxQueueSize)) {
    pthread_mutex_unlock(&m_mutexReceiveQueue);
    spdlog::warn("[vscpl2drv-rpi-veml7700] Receive queue full, dropping event.");
    return VSCP_ERROR_FIFO_FULL;
  }
  m_receiveQueue.push_back((vscpEvent *) pEvent);
  pthread_mutex_unlock(&m_mutexReceiveQueue);
  sem_post(&m_semReceiveQueue);
  return VSCP_ERROR_SUCCESS;
}

//////////////////////////////////////////////////////////////////////
// addEvent2ReceiveQueue
//

int
CVeml7700Drv::addEvent2ReceiveQueue(vscpEventEx &ex)
{
  vscpEvent *pev = new vscpEvent();
  if (NULL == pev) {
    spdlog::error("[vscpl2drv-rpi-veml7700] addEvent2ReceiveQueue - Unable to allocate event storage.");
    return VSCP_ERROR_MEMORY;
  }

  pev->pdata = NULL;

  if (!vscp_convertEventExToEvent(pev, &ex)) {
    spdlog::error("[vscpl2drv-rpi-veml7700] Failed to convert event from ex to ev.");
    vscp_deleteEvent(pev);
    return VSCP_ERROR_ERROR;
  }

  // The rx-filter is for events from the host: the driver's own events
  // always go to the host
  if (VSCP_ERROR_SUCCESS != addEvent2ReceiveQueue(pev)) {
    vscp_deleteEvent(pev);
    return VSCP_ERROR_FIFO_FULL;
  }

  return VSCP_ERROR_SUCCESS;
}

///////////////////////////////////////////////////////////////////////////////
// openSensors
//

size_t
CVeml7700Drv::openSensors(void)
{
  closeSensors();

  std::set<std::string> used; // Buses already in use (at the VEML7700 address)
  std::set<uint8_t> indexes;  // Sensor indexes already in use
  auto now = std::chrono::steady_clock::now();

  auto initSensor = [&](sensor_t &sensor) {
    sensor.factor        = 1.0;
    sensor.offset        = 0;
    sensor.bAutodetected = false;
    sensor.bLostReported = false;
    sensor.bOverReported = false;
    sensor.gain          = m_gain;
    sensor.it            = m_it;
    sensor.bDue          = false;
    sensor.changes       = 0;
    sensor.readyAt       = now;
    sensor.psensor       = NULL;
  };

  // The configured sensors
  for (const json &j : m_j_sensors) {
    if (!j.is_object()) {
      spdlog::error("[vscpl2drv-rpi-veml7700] A sensor must be an object: {}", j.dump());
      continue;
    }
    if (!j.value("enable", true)) {
      continue;
    }

    sensor_t sensor;
    initSensor(sensor);
    sensor.device = j.value("device", std::string());
    if (sensor.device.empty()) {
      spdlog::error("[vscpl2drv-rpi-veml7700] A sensor has no 'device': {}", j.dump());
      continue;
    }
    sensor.address = VEML7700_ADDRESS;
    readConfigAddress(j, "address", sensor.address);
    sensor.name    = j.value("name", sensor.device);
    sensor.index   = m_index;
    sensor.zone    = m_zone;
    sensor.subzone = m_subzone;
    readConfigByte(j, "index", sensor.index);
    readConfigByte(j, "zone", sensor.zone);
    readConfigByte(j, "subzone", sensor.subzone);
    readConfigValue(j, "factor", sensor.factor);
    readConfigValue(j, "offset", sensor.offset);

    sensor.psensor = new CVeml7700();
    std::string errmsg;
    if (!sensor.psensor->open(sensor.device, sensor.address, errmsg)) {
      spdlog::error("[vscpl2drv-rpi-veml7700] {}: {}", sensor.name, errmsg);
      delete sensor.psensor;
      continue;
    }

    used.insert(sensor.device + "@" + std::to_string(sensor.address));
    indexes.insert(sensor.index);
    m_sensors.push_back(sensor);
    spdlog::info("[vscpl2drv-rpi-veml7700] Sensor '{}' on {} at 0x{:02X}: index {}, zone {}, subzone {}.",
                 sensor.name,
                 sensor.device,
                 sensor.address,
                 sensor.index,
                 sensor.zone,
                 sensor.subzone);
  }

  if (!m_bAutodetect) {
    return m_sensors.size();
  }

  // The buses to look at: the configured list, or all I2C buses
  std::vector<std::string> candidates = m_autodetectDevices;
  if (candidates.empty()) {
    candidates = CI2c::listBuses();
  }

  // A VEML7700 answers at its address with the device id in its ID register
  for (const std::string &dev : candidates) {
    if (used.count(dev + "@" + std::to_string(VEML7700_ADDRESS))) {
      continue;
    }
    CVeml7700 *psensor = new CVeml7700();
    std::string errmsg;
    if (!psensor->open(dev, VEML7700_ADDRESS, errmsg)) {
      spdlog::debug("[vscpl2drv-rpi-veml7700] Autodetect: {}", errmsg);
      delete psensor;
      continue;
    }
    if (!psensor->probe()) {
      spdlog::debug("[vscpl2drv-rpi-veml7700] Autodetect: no VEML7700 on {}.", dev);
      delete psensor;
      continue;
    }

    sensor_t sensor;
    initSensor(sensor);
    sensor.device  = dev;
    sensor.address = VEML7700_ADDRESS;
    sensor.name    = dev;
    // The first free sensor index from 'index'
    uint8_t index = m_index;
    while (indexes.count(index) && (index < 255)) {
      index++;
    }
    sensor.index         = index;
    sensor.zone          = m_zone;
    sensor.subzone       = m_subzone;
    sensor.bAutodetected = true;
    sensor.psensor       = psensor;
    indexes.insert(index);
    m_sensors.push_back(sensor);
    spdlog::info("[vscpl2drv-rpi-veml7700] Found a VEML7700 on {}: index {}, zone {}, subzone {}.",
                 sensor.device,
                 sensor.index,
                 sensor.zone,
                 sensor.subzone);
  }

  return m_sensors.size();
}

///////////////////////////////////////////////////////////////////////////////
// closeSensors
//

void
CVeml7700Drv::closeSensors(void)
{
  for (sensor_t &sensor : m_sensors) {
    delete sensor.psensor; // Shuts the sensor down
    sensor.psensor = NULL;
  }
  m_sensors.clear();
}

///////////////////////////////////////////////////////////////////////////////
// workerStarted
//

void
CVeml7700Drv::workerStarted(void)
{
  // The first reading right away: it sets the sensors up
  m_nextRead = std::chrono::steady_clock::now();
}

///////////////////////////////////////////////////////////////////////////////
// handleHostEvent
//

void
CVeml7700Drv::handleHostEvent(const vscpEvent * /*pEvent*/)
{
  // The driver only sends events
}

///////////////////////////////////////////////////////////////////////////////
// poll
//

void
CVeml7700Drv::poll(void)
{
  auto now = std::chrono::steady_clock::now();
  if (now >= m_nextRead) {
    m_nextRead += std::chrono::microseconds(static_cast<int64_t>(m_interval * 1e6));
    if (m_nextRead < now) {
      m_nextRead = now + std::chrono::microseconds(static_cast<int64_t>(m_interval * 1e6));
    }
    for (sensor_t &sensor : m_sensors) {
      sensor.bDue = true;
    }
  }

  // Each sensor is read when its count is there (a sensor whose range was
  // changed waits for an integration with the new settings)
  for (sensor_t &sensor : m_sensors) {
    if (sensor.bDue && (now >= sensor.readyAt)) {
      readSensor(sensor);
    }
  }
}

///////////////////////////////////////////////////////////////////////////////
// readSensor
//

void
CVeml7700Drv::readSensor(sensor_t &sensor)
{
  auto now = std::chrono::steady_clock::now();

  auto lost = [&](void) {
    sensor.bDue    = false;
    sensor.changes = 0;
    if (!sensor.bLostReported) {
      spdlog::error("[vscpl2drv-rpi-veml7700] Sensor '{}' ({} at 0x{:02X}) does not answer.",
                    sensor.name,
                    sensor.device,
                    sensor.address);
      sensor.bLostReported = true;
      if (m_bReportErrors) {
        sendSensorError(sensor, VSCP_TYPE_ERROR_HARDWARE);
      }
    }
  };

  // The sensor must measure with the settings: it is set up the first time,
  // and again if it has lost power (then it is shut down)
  uint16_t conf = 0;
  if (!sensor.psensor->readRegister(VEML7700_REG_ALS_CONF, conf)) {
    lost();
    return;
  }
  uint16_t want = CVeml7700::makeConfig(sensor.gain, sensor.it);
  if (conf != want) {
    if (!sensor.psensor->writeRegister(VEML7700_REG_PSM, 0) ||
        !sensor.psensor->writeRegister(VEML7700_REG_ALS_CONF, want)) {
      lost();
      return;
    }
    spdlog::debug("[vscpl2drv-rpi-veml7700] Sensor '{}' set up: gain {}, {} ms (was 0x{:04X}).",
                  sensor.name,
                  CVeml7700::gainValue(sensor.gain),
                  CVeml7700::integrationTime(sensor.it),
                  conf);
    sensor.readyAt = now + settleTime(sensor.it, sensor.it);
    return;
  }

  if (sensor.bLostReported) {
    spdlog::info("[vscpl2drv-rpi-veml7700] Sensor '{}' answers again.", sensor.name);
    sensor.bLostReported = false;
  }

  uint16_t raw = 0;
  if (!sensor.psensor->readAls(raw)) {
    lost();
    return;
  }

  // Another gain or integration time if the count is out of range
  uint8_t gain = sensor.gain;
  uint8_t it   = sensor.it;
  if (m_bAutoRange && (sensor.changes < VEML7700_MAX_RANGE_CHANGES) && chooseRange(raw, gain, it)) {
    if (m_bDebug) {
      spdlog::debug("[vscpl2drv-rpi-veml7700] Sensor '{}': count {} with gain {}, {} ms; now gain {}, {} ms.",
                    sensor.name,
                    raw,
                    CVeml7700::gainValue(sensor.gain),
                    CVeml7700::integrationTime(sensor.it),
                    CVeml7700::gainValue(gain),
                    CVeml7700::integrationTime(it));
    }
    if (!sensor.psensor->writeRegister(VEML7700_REG_ALS_CONF, CVeml7700::makeConfig(gain, it))) {
      lost();
      return;
    }
    sensor.readyAt = now + settleTime(sensor.it, it);
    sensor.gain    = gain;
    sensor.it      = it;
    sensor.changes++;
    return;
  }
  sensor.bDue    = false;
  sensor.changes = 0;

  if (65535 == raw) {
    if (!sensor.bOverReported) {
      spdlog::warn(
        "[vscpl2drv-rpi-veml7700] Sensor '{}': too much light for gain {} and {} ms; the reading is too low.",
        sensor.name,
        CVeml7700::gainValue(sensor.gain),
        CVeml7700::integrationTime(sensor.it));
      sensor.bOverReported = true;
    }
  }
  else {
    sensor.bOverReported = false;
  }

  double lux = toLux(raw, sensor.gain, sensor.it, m_bCorrection) * sensor.factor + sensor.offset;
  if (lux < 0) {
    lux = 0;
  }
  if (m_bDebug) {
    spdlog::debug("[vscpl2drv-rpi-veml7700] Sensor '{}': {:.4f} lx (count {}, gain {}, {} ms).",
                  sensor.name,
                  lux,
                  raw,
                  CVeml7700::gainValue(sensor.gain),
                  CVeml7700::integrationTime(sensor.it));
  }

  vscpEventEx ex;
  if (!makeMeasurementEvent(ex, sensor, lux)) {
    spdlog::error("[vscpl2drv-rpi-veml7700] Failed to make the measurement event of sensor '{}'.", sensor.name);
    return;
  }
  if (VSCP_ERROR_SUCCESS != addEvent2ReceiveQueue(ex)) {
    spdlog::warn("[vscpl2drv-rpi-veml7700] The measurement of sensor '{}' was dropped (queue full).", sensor.name);
  }
}

///////////////////////////////////////////////////////////////////////////////
// chooseRange
//

bool
CVeml7700Drv::chooseRange(uint16_t raw, uint8_t &gain, uint8_t &it)
{
  if ((raw < 65535) && (raw >= VEML7700_RANGE_LOW) && (raw <= VEML7700_RANGE_HIGH)) {
    return false;
  }

  // The most sensitive step where the light gives at most RANGE_HIGH counts.
  // A full count only tells that there is more light: the least sensitive
  // step then.
  const size_t n = sizeof(g_ranges) / sizeof(g_ranges[0]);
  size_t pick    = n - 1;
  if (raw < 65535) {
    double lux = raw * CVeml7700::resolution(gain, it);
    for (size_t i = 0; i < n; i++) {
      if (lux / CVeml7700::resolution(g_ranges[i].gain, g_ranges[i].it) <= VEML7700_RANGE_HIGH) {
        pick = i;
        break;
      }
    }
  }

  if ((g_ranges[pick].gain == gain) && (g_ranges[pick].it == it)) {
    return false;
  }
  gain = g_ranges[pick].gain;
  it   = g_ranges[pick].it;
  return true;
}

///////////////////////////////////////////////////////////////////////////////
// toLux
//

double
CVeml7700Drv::toLux(uint16_t raw, uint8_t gain, uint8_t it, bool bCorrection)
{
  double lux = raw * CVeml7700::resolution(gain, it);
  if (bCorrection && (lux > 1000)) {
    lux = CVeml7700::correct(lux);
  }
  return lux;
}

// Store a value MSB first
static void
putBigEndian(uint8_t *p, const void *pvalue, size_t size)
{
  const uint8_t *v = static_cast<const uint8_t *>(pvalue);
  for (size_t i = 0; i < size; i++) {
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    p[i] = v[size - 1 - i];
#else
    p[i] = v[i];
#endif
  }
}

///////////////////////////////////////////////////////////////////////////////
// makeMeasurementEvent
//

bool
CVeml7700Drv::makeMeasurementEvent(vscpEventEx &ex, const sensor_t &sensor, double lux)
{
  // Lux is the standard unit (0) of illuminance
  const uint8_t unit = 0;

  memset(&ex, 0, sizeof(ex));
  ex.head       = VSCP_PRIORITY_NORMAL;
  ex.vscp_class = m_vscpClass;
  ex.vscp_type  = VSCP_TYPE_MEASUREMENT_ILLUMINANCE;
  memcpy(ex.GUID, m_guid.getGUID(), 16);
  vscp_setEventExToNow(&ex);

  switch (m_vscpClass) {

    case VSCP_CLASS1_MEASUREMENT: {
      // Sensor index 0-7 in the data coding byte
      uint8_t idx = sensor.index & 7;
      if (measurementCoding::STRING == m_coding) {
        return vscp_makeStringMeasurementEventEx(&ex, lux, unit, idx);
      }
      if (measurementCoding::NORMALIZED == m_coding) {
        uint16_t size = 0;
        if (!vscp_convertFloatToNormalizedEventData(ex.data, &size, lux, unit, idx)) {
          return false;
        }
        ex.sizeData = size;
        return true;
      }
      return vscp_makeFloatMeasurementEventEx(&ex, static_cast<float>(lux), unit, idx);
    }

    case VSCP_CLASS1_MEASUREMENT64: {
      putBigEndian(ex.data, &lux, 8);
      ex.sizeData = 8;
      return true;
    }

    case VSCP_CLASS1_MEASUREMENT32: {
      float value = static_cast<float>(lux);
      putBigEndian(ex.data, &value, 4);
      ex.sizeData = 4;
      return true;
    }

    case VSCP_CLASS1_MEASUREZONE: {
      // Index, zone, subzone, then a normalized integer
      uint8_t buf[VSCP_LEVEL2_MAXDATA];
      uint16_t size = 0;
      if (!vscp_convertFloatToNormalizedEventData(buf, &size, lux, unit, 0) || (size > 5)) {
        return false;
      }
      ex.data[0] = sensor.index;
      ex.data[1] = sensor.zone;
      ex.data[2] = sensor.subzone;
      memcpy(ex.data + 3, buf, size);
      ex.sizeData = 3 + size;
      return true;
    }

    case VSCP_CLASS2_MEASUREMENT_STR:
      return vscp_makeLevel2StringMeasurementEventEx(&ex,
                                                     VSCP_TYPE_MEASUREMENT_ILLUMINANCE,
                                                     lux,
                                                     unit,
                                                     sensor.index,
                                                     sensor.zone,
                                                     sensor.subzone);

    case VSCP_CLASS2_MEASUREMENT_FLOAT:
      return vscp_makeLevel2FloatMeasurementEventEx(&ex,
                                                    VSCP_TYPE_MEASUREMENT_ILLUMINANCE,
                                                    lux,
                                                    unit,
                                                    sensor.index,
                                                    sensor.zone,
                                                    sensor.subzone);
  }

  return false;
}

///////////////////////////////////////////////////////////////////////////////
// sendSensorError
//

void
CVeml7700Drv::sendSensorError(const sensor_t &sensor, uint16_t type)
{
  vscpEventEx ex;
  memset(&ex, 0, sizeof(ex));
  ex.head       = VSCP_PRIORITY_NORMAL;
  ex.vscp_class = VSCP_CLASS1_ERROR;
  ex.vscp_type  = type;
  memcpy(ex.GUID, m_guid.getGUID(), 16);
  ex.sizeData = 3;
  ex.data[0]  = sensor.index;
  ex.data[1]  = sensor.zone;
  ex.data[2]  = sensor.subzone;
  vscp_setEventExToNow(&ex);
  addEvent2ReceiveQueue(ex);
}

///////////////////////////////////////////////////////////////////////////////
//                           Worker thread
///////////////////////////////////////////////////////////////////////////////

//
// The worker thread reads the sensors at the configured interval (poll) and
// drops the events from the host: the driver acts on none of them.
//

void *
workerThread(void *pData)
{
  CVeml7700Drv *pDrv = (CVeml7700Drv *) pData;
  if (NULL == pDrv) {
    spdlog::error("[vscpl2drv-rpi-veml7700] workerThread: Invalid CVeml7700Drv pointer.");
    return NULL;
  }

  spdlog::info("[vscpl2drv-rpi-veml7700] Worker thread started.");

  pDrv->workerStarted();

  while (!pDrv->m_bQuit) {

    //--------------------------------------------------------------------
    // Wait (max 100 ms) for an event from the host to send to the device
    //--------------------------------------------------------------------

    bool bEventAvailable = false;

    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) == -1) {
      continue;
    }
    ts.tv_nsec += 50 * 1000000L; // 50 ms
    if (ts.tv_nsec >= 1000000000) {
      ts.tv_sec++;
      ts.tv_nsec -= 1000000000;
    }
    if (sem_timedwait(&pDrv->m_semSendQueue, &ts) == 0) {
      bEventAvailable = true;
    }

    if (bEventAvailable && !pDrv->m_bQuit) {

      // Get the event from the send queue
      vscpEvent *pEvent = NULL;
      pthread_mutex_lock(&pDrv->m_mutexSendQueue);
      if (!pDrv->m_sendQueue.empty()) {
        pEvent = pDrv->m_sendQueue.front();
        pDrv->m_sendQueue.pop_front();
      }
      pthread_mutex_unlock(&pDrv->m_mutexSendQueue);

      if (NULL == pEvent) {
        continue;
      }

      if (pDrv->m_bDebug) {
        std::string str;
        vscp_convertEventToString(str, pEvent);
        spdlog::debug("[vscpl2drv-rpi-veml7700] Event from host: {}", str);
      }

      if (vscp_doLevel2Filter(pEvent, &pDrv->m_rxfilter)) {
        pDrv->handleHostEvent(pEvent);
      }
      vscp_deleteEvent_v2(&pEvent);
    }

    // Periodic work (readings, timers, polling)
    pDrv->poll();
  }

  spdlog::info("[vscpl2drv-rpi-veml7700] Worker thread terminated.");

  return NULL;
}
