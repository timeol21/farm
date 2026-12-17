#include "data_layer/device/device_manager.h"

#include <chrono>

#include "common/log/logger.h"
#include "data_layer/device/device_factory.h"

namespace check
{

DeviceManager::DeviceManager(NetworkGatewayService& gateway,
                             FrameBuffer& frameBuffer,
                             DeviceDataBuffer& dataBuffer)
    : gateway_(gateway),
      frameBuffer_(frameBuffer),
      dataBuffer_(dataBuffer)
{
}

DeviceManager::~DeviceManager()
{
    stopPolling();
    stopAll();
}

bool DeviceManager::load(const std::vector<DeviceSpec>& configs)
{
    std::lock_guard<std::mutex> lock(mutex_);
    table_.clear();

    // 首次装载前注册内置工厂；重复调用幂等
    DeviceFactoryRegistry::instance().registerBuiltins();

    size_t skippedChild = 0;
    size_t skippedOff   = 0;

    for (size_t i = 0; i < configs.size(); ++i)
    {
        const DeviceSpec& cfg = configs[i];

        if (!cfg.enabled)
        {
            ++skippedOff;
            continue;
        }

        // 子设备不单独加入全局设备表，收敛在父设备内部
        if (!cfg.parentId.empty())
        {
            ++skippedChild;
            continue;
        }

        std::unique_ptr<DeviceBase> device =
            DeviceFactoryRegistry::instance().create(cfg, gateway_, frameBuffer_, dataBuffer_);

        if (!device)
        {
            continue;
        }

        if (table_.find(cfg.id) != table_.end())
        {
            LOG_WARN("DeviceManager 设备 ID 重复，跳过: %s", cfg.id.c_str());
            continue;
        }

        table_[cfg.id] = std::move(device);
    }

    LOG_INFO("DeviceManager 装载完成: %u 台（禁用 %u，子设备收敛 %u）",
             (unsigned)table_.size(), (unsigned)skippedOff, (unsigned)skippedChild);
    return true;
}

bool DeviceManager::initAll()
{
    std::lock_guard<std::mutex> lock(mutex_);

    for (std::map<DeviceId, std::unique_ptr<DeviceBase> >::iterator it = table_.begin();
         it != table_.end(); ++it)
    {
        it->second->init();
    }
    return true;
}

bool DeviceManager::startAll()
{
    std::lock_guard<std::mutex> lock(mutex_);

    if (started_)
    {
        return true;
    }

    for (std::map<DeviceId, std::unique_ptr<DeviceBase> >::iterator it = table_.begin();
         it != table_.end(); ++it)
    {
        it->second->start();
    }

    started_ = true;
    return true;
}

bool DeviceManager::stopAll()
{
    std::lock_guard<std::mutex> lock(mutex_);

    if (!started_)
    {
        return true;
    }

    for (std::map<DeviceId, std::unique_ptr<DeviceBase> >::iterator it = table_.begin();
         it != table_.end(); ++it)
    {
        it->second->stop();
    }

    started_ = false;
    return true;
}

void DeviceManager::startPolling()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (polling_)
        {
            return;
        }
        polling_ = true;
        quit_    = false;
    }

    pollThread_ = std::thread(&DeviceManager::pollLoop, this);
    LOG_INFO("DeviceManager 轮询线程已启动");
}

void DeviceManager::stopPolling()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!polling_)
        {
            return;
        }
        quit_ = true;
    }

    if (pollThread_.joinable())
    {
        pollThread_.join();
    }

    std::lock_guard<std::mutex> lock(mutex_);
    polling_ = false;
    LOG_INFO("DeviceManager 轮询线程已停止");
}

DeviceBase* DeviceManager::get(const DeviceId& id)
{
    std::lock_guard<std::mutex> lock(mutex_);
    std::map<DeviceId, std::unique_ptr<DeviceBase> >::iterator it = table_.find(id);
    return (it == table_.end()) ? nullptr : it->second.get();
}

size_t DeviceManager::count() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return table_.size();
}

std::vector<DeviceId> DeviceManager::ids() const
{
    std::lock_guard<std::mutex> lock(mutex_);

    std::vector<DeviceId> list;
    for (std::map<DeviceId, std::unique_ptr<DeviceBase> >::const_iterator it = table_.begin();
         it != table_.end(); ++it)
    {
        list.push_back(it->first);
    }
    return list;
}

void DeviceManager::pollLoop()
{
    while (true)
    {
        std::vector<DeviceBase*> snapshot;

        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (quit_)
            {
                return;
            }
            for (std::map<DeviceId, std::unique_ptr<DeviceBase> >::iterator it = table_.begin();
                 it != table_.end(); ++it)
            {
                snapshot.push_back(it->second.get());
            }
        }

        // 锁外轮询，避免设备操作阻塞设备表
        for (size_t i = 0; i < snapshot.size(); ++i)
        {
            snapshot[i]->poll();
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
}

} // namespace check
