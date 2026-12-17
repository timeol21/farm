#ifndef CHECK_COMMON_CONFIG_H
#define CHECK_COMMON_CONFIG_H

#include <string>

#include "nlohmann/json.hpp"

namespace check
{

/*
    配置类（基础设施）
    职责：统一承载 system / protocol / buffer 等结构化配置。
    约束：必须在系统启动最早阶段加载（早于日志与定时器），
          之后所有组件通过本类取参数。
*/
class Config
{
public:
    // 既可作单例（instance()），也可作普通成员被持有（ConfigManager 各段配置）
    Config() = default;
    Config(const Config&) = delete;
    Config& operator=(const Config&) = delete;

    static Config& instance();

    // 加载 JSON 配置文件；失败返回 false，不抛异常
    bool load(const std::string& path);

    bool loaded() const { return loaded_; }
    const std::string& path() const { return path_; }

    // 以点号路径读取，如 getString("system.log_level", "info")
    std::string getString(const std::string& keyPath, const std::string& def = "") const;
    int         getInt(const std::string& keyPath, int def = 0) const;
    bool        getBool(const std::string& keyPath, bool def = false) const;
    bool        has(const std::string& keyPath) const;

    // 原始 JSON（给需要整段配置的模块用）
    const nlohmann::json& raw() const { return root_; }

private:
    const nlohmann::json* find(const std::string& keyPath) const;

    nlohmann::json root_;
    std::string    path_;
    bool           loaded_ = false;
};

} // namespace check

#endif // CHECK_COMMON_CONFIG_H
