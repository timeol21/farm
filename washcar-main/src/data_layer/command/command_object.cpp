#include "data_layer/command/command_object.h"

#include <chrono>

CommandEntity::CommandEntity(std::string cmdId, int type, std::string deviceId)
    : cmdId(std::move(cmdId)),
      deviceId(std::move(deviceId)),
      type(type),
      createTime(static_cast<int64_t>(std::chrono::duration_cast<std::chrono::seconds>(
          std::chrono::system_clock::now().time_since_epoch()).count())),
      updateTime(0)
{
}
