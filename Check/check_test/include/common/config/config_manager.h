#ifndef CHECK_COMMON_CONFIG_MANAGER_H
#define CHECK_COMMON_CONFIG_MANAGER_H

#include <string>
#include <vector>

#include "common/config/config.h"
#include "common/config/device_spec.h"

namespace check
{

/*
    基础设施 · 配置总入口
    职责：一次性加载 config/ 下四份配置并校验齐全，向各层提供只读视图。
    约束：
      - common 层内部只依赖 Config（单文件 JSON 访问器）
      - 各层不得直接拼配置文件路径，也不得再出现裸键名字符串散落各处
    四份配置分工：
      system.json     盒子身份 / 资源守护 / 存储策略 / 日志 / 定时
      devices.json    物理设备清单，由 DeviceSpecBuilder 解析为 DeviceSpec 列表
      protocols.json  对外协议通道 web / mqtt / tcp
      ai.json         推理引擎 / 模型 / 阈值 / 图片目录 / 判定规则
    约束：devices.json 在 load() 阶段一次性解析完成，数据层只取模型，不碰 JSON。
*/
class ConfigManager
{
public:
    static ConfigManager& instance();

    // configDir 为绝对路径；任一份缺失或解析失败即返回 false
    bool load(const std::string& configDir);

    bool loaded() const { return loaded_; }

    const Config& system()    const { return system_; }
    const Config& protocols() const { return protocols_; }
    const Config& ai()        const { return ai_; }

    // 已解析完成的设备配置（只读）
    const std::vector<DeviceSpec>& devices() const { return devices_; }

    const std::string& devicesFile() const { return devicesFile_; }
    const std::string& configDir()   const { return configDir_; }

private:
    ConfigManager() = default;

    Config                   system_;
    Config                   protocols_;
    Config                   ai_;
    std::vector<DeviceSpec>  devices_;
    std::string              configDir_;
    std::string              devicesFile_;
    bool                     loaded_ = false;
};

} // namespace check

#endif // CHECK_COMMON_CONFIG_MANAGER_H
