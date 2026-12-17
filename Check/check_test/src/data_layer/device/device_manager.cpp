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
    // 注意：装载阶段持锁，但 bind() 会回调 get() 再次加锁（非递归锁会死锁），
    // 因此这里只做"建对象入表"，绑定动作放到锁外执行。
    std::vector<DeviceBase*> created;
    size_t deviceCount = 0;
    size_t skippedChild = 0;
    size_t skippedOff   = 0;

    {
    std::lock_guard<std::mutex> lock(mutex_);
    table_.clear();
    nextPollMs_.clear();

    // 首次装载前注册内置工厂；重复调用幂等
    DeviceFactoryRegistry::instance().registerBuiltins();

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

    deviceCount = table_.size();
    for (std::map<DeviceId, std::unique_ptr<DeviceBase> >::iterator it = table_.begin();
         it != table_.end(); ++it)
    {
        created.push_back(it->second.get());
    }
    }   // 释放锁之后再绑定，避免 get() 重入死锁

    // 设备间依赖绑定（例：探头 → PLC）。必须在全部设备入表之后做，
    // 否则探头可能找不到比它后创建的 PLC。
    for (size_t i = 0; i < created.size(); ++i)
    {
        created[i]->bind(*this);
    }

    LOG_INFO("DeviceManager 装载完成: %u 台（禁用 %u，子设备收敛 %u）",
             (unsigned)deviceCount, (unsigned)skippedOff, (unsigned)skippedChild);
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
        std::vector<DeviceBase*> due;
        int64_t waitMs = 200;

        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (quit_)
            {
                return;
            }

            const uint64_t now = nowMs();
            int64_t        minWait = 200;

            for (std::map<DeviceId, std::unique_ptr<DeviceBase> >::iterator it = table_.begin();
                 it != table_.end(); ++it)
            {
                int interval = it->second->config().pollIntervalMs;
                if (interval <= 0)
                {
                    interval = 200;
                }

                std::map<DeviceId, uint64_t>::iterator slot = nextPollMs_.find(it->first);
                if (slot == nextPollMs_.end())
                {
                    slot = nextPollMs_.insert(
                        std::make_pair(it->first, (uint64_t)0)).first;
                }

                int64_t remaining = 0;
                if (now >= slot->second)
                {
                    slot->second = now + (uint64_t)interval;
                    due.push_back(it->second.get());
                    remaining = interval;       // 本轮到点，下次在 interval 之后
                }
                else
                {
                    remaining = (int64_t)(slot->second - now);
                }

                // 必须把所有设备（含本轮已处理的）都纳入，否则 sleep 会退化成固定 200 ms，
                // 探头这类 20 ms 的设备就变成 200 ms 采样，短脉冲会漏。
                if (remaining < minWait)
                {
                    minWait = remaining;
                }
            }

            waitMs = minWait;
        }

        // 锁外轮询，避免设备操作阻塞设备表
        for (size_t i = 0; i < due.size(); ++i)
        {
            due[i]->poll();
        }

        if (waitMs < 5)
        {
            waitMs = 5;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(waitMs));
    }
}

} // namespace check
