#include "common/config/config_manager.h"

#include "common/config/device_spec_builder.h"
#include "common/log/logger.h"

namespace check
{

ConfigManager& ConfigManager::instance()
{
    static ConfigManager manager;
    return manager;
}

bool ConfigManager::load(const std::string& configDir)
{
    configDir_  = configDir;
    loaded_     = false;

    const std::string systemFile    = configDir_ + "/system.json";
    const std::string protocolFile  = configDir_ + "/protocols.json";
    const std::string aiFile        = configDir_ + "/ai.json";
    const std::string deviceFile    = configDir_ + "/devices.json";

    if (!system_.load(systemFile))
    {
        LOG_ERROR("配置缺失或解析失败: %s", systemFile.c_str());
        return false;
    }
    if (!protocols_.load(protocolFile))
    {
        LOG_ERROR("配置缺失或解析失败: %s", protocolFile.c_str());
        return false;
    }
    if (!ai_.load(aiFile))
    {
        LOG_ERROR("配置缺失或解析失败: %s", aiFile.c_str());
        return false;
    }

    devicesFile_ = deviceFile;

    // 设备清单在加载阶段一次性解析为模型，数据层不再自行读 JSON
    if (!DeviceSpecBuilder::buildAll(devicesFile_, devices_))
    {
        LOG_ERROR("配置解析失败: %s", devicesFile_.c_str());
        devices_.clear();
        return false;
    }

    loaded_      = true;

    LOG_INFO("配置加载完成: system / devices / protocols / ai（设备 %u 台）",
             (unsigned)devices_.size());
    return true;
}

} // namespace check
