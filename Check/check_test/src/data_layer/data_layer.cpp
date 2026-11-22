#include "data_layer/data_layer.h"

#include "common/config/config_manager.h"
#include "common/log/logger.h"
#include "common/paths/paths.h"

namespace check
{

DataLayer::DataLayer(FrameBuffer& frameBuffer, DeviceDataBuffer& dataBuffer)
    : gateway_()
    , devices_(gateway_, frameBuffer, dataBuffer)
{
}

DataLayer::~DataLayer()
{
    stop();
}

bool DataLayer::init()
{
    // 设备配置已在 ConfigManager::load() 阶段解析完成，本层只取模型
    const std::vector<DeviceSpec>& configs = ConfigManager::instance().devices();

    if (configs.empty())
    {
        LOG_ERROR("设备配置为空，请检查 %s",
                  ConfigManager::instance().devicesFile().c_str());
        return false;
    }

    if (!devices_.load(configs))
    {
        LOG_ERROR("设备对象装配失败");
        return false;
    }

    prepareImageDirs(configs);

    return true;
}

/*
    预热图片目录，同时验证路径体系是否正确：
      <root>/photo/raw/<相机>/<YYYYMMDD_HH>/
      <root>/photo/result/<相机>/<YYYYMMDD_HH>/
      <root>/photo/result_txt/<相机>/<YYYYMMDD_HH>/   （识别结果文本，目录定义在 ai.json）
      <root>/photo/archive/<相机>/<YYYYMMDD_HH>/
    分区目录由 Paths 统一生成，各层不得自行拼接。
*/
void DataLayer::prepareImageDirs(const std::vector<DeviceSpec>& configs)
{
    const Config& system = ConfigManager::instance().system();
    const std::string resultDir  = system.getString("storage.result_dir", "photo/result");
    const std::string archiveDir = system.getString("storage.archive_dir", "photo/archive");

    // 结果文本目录只在 ai.json 里定义，避免两处配置打架
    const std::string txtDir =
        ConfigManager::instance().ai().getString("io.result_txt_dir", "photo/result_txt");

    unsigned cameras = 0;
    for (size_t i = 0; i < configs.size(); ++i)
    {
        const DeviceSpec& cfg = configs[i];
        if (cfg.type != DeviceType::SERIAL_CAMERA || !cfg.enabled)
        {
            continue;
        }
        if (cfg.image.subdir.empty())
        {
            LOG_WARN("设备[%s] 未配置 image.subdir，跳过目录准备", cfg.id.c_str());
            continue;
        }

        const std::string rawHour = Paths::ensureHourlyDir(cfg.image.savePath, cfg.image.subdir);
        if (rawHour.empty())
        {
            LOG_ERROR("图片目录创建失败: %s/%s", cfg.image.savePath.c_str(), cfg.image.subdir.c_str());
            continue;
        }

        Paths::ensureHourlyDir(resultDir, cfg.image.subdir);
        Paths::ensureHourlyDir(txtDir, cfg.image.subdir);
        Paths::ensureHourlyDir(archiveDir, cfg.image.subdir);
        ++cameras;
    }

    LOG_INFO("图片目录就绪：相机 %u 台，当前分区 %s", cameras, Paths::hourStamp().c_str());
}

bool DataLayer::start()
{
    if (started_)
    {
        return true;
    }

    gateway_.start();
    devices_.initAll();
    devices_.startAll();
    devices_.startPolling();
    started_ = true;

    LOG_INFO("数据层就绪：设备 %u 台", (unsigned)devices_.count());
    return true;
}

void DataLayer::stop()
{
    if (!started_)
    {
        return;
    }

    devices_.stopPolling();
    devices_.stopAll();
    gateway_.stop();
    started_ = false;

    LOG_INFO("数据层已停止");
}

} // namespace check
