#ifndef CHECK_COMMON_CONFIG_DEVICE_SPEC_BUILDER_H
#define CHECK_COMMON_CONFIG_DEVICE_SPEC_BUILDER_H

#include <string>
#include <vector>

#include "common/config/device_spec.h"
#include "nlohmann/json.hpp"

namespace check
{

/*
    基础设施 · 设备配置建造者（建造者模式）
    职责：把 devices.json 中一条结构复杂的设备记录，按固定步骤组装成 DeviceSpec。
          解析顺序与默认值全部收敛在此，上层不再出现任何 JSON 字段名。
    用法：
        DeviceSpec spec;
        if (!DeviceSpecBuilder::build(item, spec)) { 跳过该条 }
    约束：
      - 只做"JSON → 模型"的翻译，不创建任何设备对象（那是 DeviceFactory 的事）；
      - 不读文件、不依赖日志以外的模块，便于单测。
*/
class DeviceSpecBuilder
{
public:
    // 单条设备记录 → DeviceSpec；失败返回 false（缺 id 或类型非法）
    static bool build(const nlohmann::json& item, DeviceSpec& out);

    // 整份 devices.json → 设备列表；文件缺失/解析失败/缺 devices 数组返回 false
    static bool buildAll(const std::string& path, std::vector<DeviceSpec>& out);

private:
    // 各子段的装配步骤（顺序固定，缺段则保留默认值）
    static void applySerial(const nlohmann::json& item, DeviceSpec& out);
    static void applyNetwork(const nlohmann::json& item, DeviceSpec& out);
    static void applyCamera(const nlohmann::json& item, DeviceSpec& out);
    static void applyOsd(const nlohmann::json& item, DeviceSpec& out);
    static void applyImage(const nlohmann::json& item, DeviceSpec& out);
    static void applyGpio(const nlohmann::json& item, DeviceSpec& out);
    static void applyConveyor(const nlohmann::json& item, DeviceSpec& out);
    static void applyPlc(const nlohmann::json& item, DeviceSpec& out);
    static void applyProbe(const nlohmann::json& item, DeviceSpec& out);

    // 跨字段校验：分辨率只认已实现的两个值
    static void normalize(DeviceSpec& out);
};

} // namespace check

#endif // CHECK_COMMON_CONFIG_DEVICE_SPEC_BUILDER_H
