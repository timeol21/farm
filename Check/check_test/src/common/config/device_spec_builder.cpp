#include "common/config/device_spec_builder.h"

#include <cstdlib>
#include <fstream>

#include "common/log/logger.h"

namespace check
{

namespace
{
std::string optString(const nlohmann::json& node, const char* key,
                      const std::string& def)
{
    if (!node.is_object() || node.find(key) == node.end() || !node[key].is_string())
    {
        return def;
    }
    return node[key].get<std::string>();
}

int optInt(const nlohmann::json& node, const char* key, int def)
{
    if (!node.is_object() || node.find(key) == node.end() || !node[key].is_number_integer())
    {
        return def;
    }
    return node[key].get<int>();
}

bool optBool(const nlohmann::json& node, const char* key, bool def)
{
    if (!node.is_object() || node.find(key) == node.end() || !node[key].is_boolean())
    {
        return def;
    }
    return node[key].get<bool>();
}

const nlohmann::json& sub(const nlohmann::json& item, const char* key)
{
    static const nlohmann::json kEmpty = nlohmann::json::object();
    if (!item.is_object() || item.find(key) == item.end() || !item[key].is_object())
    {
        return kEmpty;
    }
    return item[key];
}
} // namespace

bool DeviceSpecBuilder::build(const nlohmann::json& item, DeviceSpec& out)
{
    out = DeviceSpec();

    out.id             = optString(item, "id", "");
    out.name           = optString(item, "name", out.id);
    out.typeName       = optString(item, "type", "UNKNOWN");
    out.type           = deviceTypeFromString(out.typeName);
    out.enabled        = optBool(item, "enabled", true);
    out.parentId       = optString(item, "parent_id", "");
    out.pollIntervalMs = optInt(item, "poll_interval_ms", 1000);

    // 相机专属：补光灯设备 id 与拍照顺序（其它类型忽略）
    out.lightId      = optString(item, "light_id", "");
    out.inspectOrder = optInt(item, "inspect_order", 0);

    if (out.id.empty())
    {
        LOG_WARN("DeviceSpecBuilder 跳过缺少 id 的设备配置");
        return false;
    }

    applySerial(item, out);
    applyNetwork(item, out);
    applyCamera(item, out);
    applyOsd(item, out);
    applyImage(item, out);
    applyGpio(item, out);
    applyConveyor(item, out);
    applyPlc(item, out);
    applyProbe(item, out);
    normalize(out);

    return true;
}

void DeviceSpecBuilder::applySerial(const nlohmann::json& item, DeviceSpec& out)
{
    const nlohmann::json& s = sub(item, "serial");
    if (s.empty())
    {
        return;
    }

    out.serial.device      = optString(s, "device", "/dev/ttyACM0");
    out.serial.baudrate    = optInt(s, "baudrate", 921600);
    out.serial.databits    = optInt(s, "databits", 8);
    out.serial.parity      = optString(s, "parity", "none");
    out.serial.stopbits    = optInt(s, "stopbits", 1);
    out.serial.flowControl = optString(s, "flow_control", "none");
    out.serial.debug       = optBool(s, "debug", false);
    out.serial.echo        = optBool(s, "echo", false);
    out.serial.txCount     = optInt(s, "tx_count", 1024);
}

void DeviceSpecBuilder::applyNetwork(const nlohmann::json& item, DeviceSpec& out)
{
    const nlohmann::json& n = sub(item, "network");
    if (n.empty())
    {
        return;
    }

    out.network.endpoint  = optString(n, "endpoint", "");
    out.network.protocol  = optString(n, "protocol", "PRIVATE");
    out.network.timeoutMs = optInt(n, "timeout_ms", 3000);
}

void DeviceSpecBuilder::applyCamera(const nlohmann::json& item, DeviceSpec& out)
{
    const nlohmann::json& cam = sub(item, "camera");
    if (!cam.empty())
    {
        out.camera.resolution       = optString(cam, "resolution", "IMAGE_SIZE_2560_1440");
        out.camera.encodingWaitMs   = optInt(cam, "encoding_wait_ms", 600);
        out.camera.interCameraGapMs = optInt(cam, "inter_camera_gap_ms", 1500);
        out.camera.retry            = optInt(cam, "retry", 1);
        out.camera.timeoutMs        = optInt(cam, "timeout_ms", 3000);
    }

    // 拍照策略与成像参数同属 camera 段，但来源是平级的 capture 对象
    const nlohmann::json& cap = sub(item, "capture");
    if (!cap.empty())
    {
        out.camera.saveOnNgOnly = optBool(cap, "save_on_ng_only", false);
    }
}

void DeviceSpecBuilder::applyOsd(const nlohmann::json& item, DeviceSpec& out)
{
    const nlohmann::json& osd = sub(item, "osd");
    if (osd.empty())
    {
        return;
    }

    out.osd.enable   = optBool(osd, "enable", true);
    out.osd.line     = optInt(osd, "line", 3);
    out.osd.format   = optString(osd, "format", "%Y%m%d %H%M%S");
    out.osd.fontType = optInt(osd, "font_type", 0);
    out.osd.x        = optInt(osd, "x", 0);
    out.osd.y        = optInt(osd, "y", 0);
    out.osd.color    = optInt(osd, "color", 0);
    out.osd.bkColor  = optInt(osd, "bk_color", 0);
}

void DeviceSpecBuilder::applyImage(const nlohmann::json& item, DeviceSpec& out)
{
    const nlohmann::json& img = sub(item, "image");
    if (img.empty())
    {
        out.image.subdir = out.id;
        return;
    }

    out.image.savePath   = optString(img, "save_path", "photo/raw");
    out.image.subdir     = optString(img, "subdir", out.id);
    out.image.filePrefix = optString(img, "file_prefix", "");
}

void DeviceSpecBuilder::applyGpio(const nlohmann::json& item, DeviceSpec& out)
{
    const nlohmann::json& gpio = sub(item, "gpio");
    if (gpio.empty())
    {
        return;
    }

    out.gpio.pin        = optInt(gpio, "pin", 0);
    out.gpio.activeHigh = optBool(gpio, "active_high", true);
    out.gpio.initState  = optString(gpio, "init_state", "off");
}

void DeviceSpecBuilder::applyConveyor(const nlohmann::json& item, DeviceSpec& out)
{
    const nlohmann::json& cv = sub(item, "conveyor");
    if (cv.empty())
    {
        return;
    }

    out.conveyor.forwardMs   = optInt(cv, "forward_ms", 3000);
    out.conveyor.reverseMs   = optInt(cv, "reverse_ms", 3000);
    out.conveyor.settleMs    = optInt(cv, "settle_ms", 500);
    out.conveyor.repeatGapMs = optInt(cv, "repeat_gap_ms", 2000);
    out.conveyor.autoReturn  = optBool(cv, "auto_return", true);

    // 自动流程（探头触发式）的等待上限：0 或负数一律回退默认值
    out.conveyor.forwardTimeoutMs = optInt(cv, "forward_timeout_ms", 8000);
    out.conveyor.reverseTimeoutMs = optInt(cv, "reverse_timeout_ms", 8000);
    out.conveyor.ejectTimeoutMs   = optInt(cv, "eject_timeout_ms", 8000);
    out.conveyor.removalConfirmMs = optInt(cv, "removal_confirm_ms", 800);
    out.conveyor.reverseMinMs     = optInt(cv, "reverse_min_ms", 300);
    out.conveyor.faultRecoverMs   = optInt(cv, "fault_recover_ms", 5000);

    // 时长必须是正数，否则流程会出现"零时长送料"这种看不出来的错
    if (out.conveyor.forwardMs <= 0 || out.conveyor.reverseMs <= 0)
    {
        LOG_WARN("设备[%s] 传送带时长非法（forward=%d reverse=%d），回退为默认值",
                 out.id.c_str(), out.conveyor.forwardMs, out.conveyor.reverseMs);
        out.conveyor.forwardMs = 3000;
        out.conveyor.reverseMs = 3000;
    }
}

/*
    PLC 段：Modbus RTU over RS485
    字段全部可选，但 port 必须与现场接线一致；coil_base 支持十进制与 "0x0400" 两种写法。
*/
void DeviceSpecBuilder::applyPlc(const nlohmann::json& item, DeviceSpec& out)
{
    const nlohmann::json& node = sub(item, "plc");
    if (node.empty())
    {
        return;
    }

    out.plc.port      = optString(node, "port", "/dev/ttyS4");
    out.plc.baudrate  = optInt(node, "baudrate", 9600);
    out.plc.databits  = optInt(node, "databits", 8);
    out.plc.parity    = optString(node, "parity", "none");
    out.plc.stopbits  = optInt(node, "stopbits", 1);
    out.plc.slaveId   = optInt(node, "slave_id", 1);
    out.plc.function  = optInt(node, "function", 1);
    out.plc.coilCount = optInt(node, "coil_count", 8);
    out.plc.timeoutMs = optInt(node, "timeout_ms", 200);
    out.plc.debug     = optBool(node, "debug", false);

    // 起始地址允许 "0x0400" 字符串或十进制整数
    if (node.find("coil_base") != node.end())
    {
        if (node["coil_base"].is_string())
        {
            out.plc.coilBase = (int)::strtol(node["coil_base"].get<std::string>().c_str(), 0, 0);
        }
        else if (node["coil_base"].is_number_integer())
        {
            out.plc.coilBase = node["coil_base"].get<int>();
        }
    }

    if (out.plc.slaveId < 1 || out.plc.slaveId > 247)
    {
        LOG_WARN("设备[%s] PLC 站号 %d 非法，回退为 1", out.id.c_str(), out.plc.slaveId);
        out.plc.slaveId = 1;
    }
    if (out.plc.coilCount < 1 || out.plc.coilCount > 64)
    {
        LOG_WARN("设备[%s] PLC 读取点数 %d 非法，回退为 8", out.id.c_str(), out.plc.coilCount);
        out.plc.coilCount = 8;
    }
}

/*
    探头段：只声明"挂在哪个 PLC 的哪个 X 点"，信号由 ProbeDevice 周期读取。
    点号支持 "X1" / "x1" / "1" 三种写法，统一归一为 X + 序号。
*/
void DeviceSpecBuilder::applyProbe(const nlohmann::json& item, DeviceSpec& out)
{
    const nlohmann::json& node = sub(item, "probe");
    if (node.empty())
    {
        return;
    }

    out.probe.plcId      = optString(node, "plc_id", "plc_main");
    out.probe.point      = optString(node, "point", "X1");
    out.probe.debounceMs = optInt(node, "debounce_ms", 40);
    out.probe.activeHigh = optBool(node, "active_high", true);

    if (out.probe.point.empty())
    {
        out.probe.point = "X1";
    }
    if (out.probe.point[0] == 'x')
    {
        out.probe.point[0] = 'X';
    }
    if (out.probe.point[0] != 'X')
    {
        out.probe.point = "X" + out.probe.point;
    }
    if (out.probe.debounceMs < 0)
    {
        out.probe.debounceMs = 0;
    }
}

void DeviceSpecBuilder::normalize(DeviceSpec& out)
{
    if (out.type == DeviceType::SERIAL_CAMERA &&
        out.camera.resolution != "IMAGE_SIZE_2560_1440" &&
        out.camera.resolution != "IMAGE_SIZE_1920_1080")
    {
        LOG_WARN("设备[%s] 分辨率 %s 未实现，回退为 IMAGE_SIZE_2560_1440",
                 out.id.c_str(), out.camera.resolution.c_str());
        out.camera.resolution = "IMAGE_SIZE_2560_1440";
    }
}

bool DeviceSpecBuilder::buildAll(const std::string& path,
                                 std::vector<DeviceSpec>& out)
{
    out.clear();

    std::ifstream ifs(path.c_str());
    if (!ifs.is_open())
    {
        LOG_ERROR("DeviceSpecBuilder 打开失败: %s", path.c_str());
        return false;
    }

    nlohmann::json root;
    try
    {
        ifs >> root;
    }
    catch (const std::exception& e)
    {
        LOG_ERROR("DeviceSpecBuilder 解析失败: %s (%s)", path.c_str(), e.what());
        return false;
    }

    if (root.find("devices") == root.end() || !root["devices"].is_array())
    {
        LOG_ERROR("DeviceSpecBuilder 缺少 devices 数组: %s", path.c_str());
        return false;
    }

    for (size_t i = 0; i < root["devices"].size(); ++i)
    {
        DeviceSpec spec;
        if (!build(root["devices"][i], spec))
        {
            continue;
        }
        out.push_back(spec);
    }

    LOG_INFO("设备配置解析完成 %u 条: %s", (unsigned)out.size(), path.c_str());
    return true;
}

} // namespace check
