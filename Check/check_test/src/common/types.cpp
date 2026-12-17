#include "common/types.h"

#include <chrono>
#include <strings.h>

namespace check
{

uint64_t nowMs()
{
    using namespace std::chrono;
    return (uint64_t)duration_cast<milliseconds>(
               system_clock::now().time_since_epoch())
        .count();
}

const char* toString(DeviceState state)
{
    switch (state)
    {
        case DeviceState::OFFLINE:    return "OFFLINE";
        case DeviceState::CONNECTING: return "CONNECTING";
        case DeviceState::ONLINE:     return "ONLINE";
        case DeviceState::ERROR:      return "ERROR";
    }
    return "UNKNOWN";
}

const char* toString(DeviceType type)
{
    switch (type)
    {
        case DeviceType::SERIAL_CAMERA:  return "SERIAL_CAMERA";
        case DeviceType::NETWORK_CAMERA: return "NETWORK_CAMERA";
        case DeviceType::PLC:            return "PLC";
        case DeviceType::GATEWAY:        return "GATEWAY";
        case DeviceType::GPIO_LIGHT:     return "GPIO_LIGHT";
        case DeviceType::CONVEYOR:       return "CONVEYOR";
        case DeviceType::PROBE:          return "PROBE";
        case DeviceType::UNKNOWN:        break;
    }
    return "UNKNOWN";
}

const char* toString(ErrorCode code)
{
    switch (code)
    {
        case ErrorCode::OK:            return "OK";
        case ErrorCode::INVALID_PARAM: return "INVALID_PARAM";
        case ErrorCode::NOT_FOUND:     return "NOT_FOUND";
        case ErrorCode::TIMEOUT:       return "TIMEOUT";
        case ErrorCode::NOT_READY:     return "NOT_READY";
        case ErrorCode::INTERNAL:      return "INTERNAL";
    }
    return "UNKNOWN";
}

DeviceType deviceTypeFromString(const std::string& name)
{
    if (strcasecmp(name.c_str(), "SERIAL_CAMERA") == 0)  return DeviceType::SERIAL_CAMERA;
    if (strcasecmp(name.c_str(), "NETWORK_CAMERA") == 0) return DeviceType::NETWORK_CAMERA;
    if (strcasecmp(name.c_str(), "PLC") == 0)            return DeviceType::PLC;
    if (strcasecmp(name.c_str(), "GATEWAY") == 0)        return DeviceType::GATEWAY;
    if (strcasecmp(name.c_str(), "GPIO_LIGHT") == 0)     return DeviceType::GPIO_LIGHT;
    if (strcasecmp(name.c_str(), "CONVEYOR") == 0)       return DeviceType::CONVEYOR;
    if (strcasecmp(name.c_str(), "PROBE") == 0)          return DeviceType::PROBE;
    return DeviceType::UNKNOWN;
}

} // namespace check
