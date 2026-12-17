#include "common/config/config.h"

#include <fstream>
#include <sstream>

namespace check
{

Config& Config::instance()
{
    static Config cfg;
    return cfg;
}

bool Config::load(const std::string& path)
{
    std::ifstream ifs(path.c_str());
    if (!ifs.is_open())
    {
        return false;
    }

    try
    {
        ifs >> root_;
    }
    catch (const std::exception&)
    {
        return false;
    }

    path_   = path;
    loaded_ = true;
    return true;
}

const nlohmann::json* Config::find(const std::string& keyPath) const
{
    if (!loaded_)
    {
        return nullptr;
    }

    const nlohmann::json* cur = &root_;
    std::string           seg;
    std::stringstream     ss(keyPath);

    while (std::getline(ss, seg, '.'))
    {
        if (seg.empty())
        {
            continue;
        }
        if (!cur->is_object() || cur->find(seg) == cur->end())
        {
            return nullptr;
        }
        cur = &(*cur)[seg];
    }
    return cur;
}

bool Config::has(const std::string& keyPath) const
{
    return find(keyPath) != nullptr;
}

std::string Config::getString(const std::string& keyPath, const std::string& def) const
{
    const nlohmann::json* node = find(keyPath);
    if (node == nullptr || !node->is_string())
    {
        return def;
    }
    return node->get<std::string>();
}

int Config::getInt(const std::string& keyPath, int def) const
{
    const nlohmann::json* node = find(keyPath);
    if (node == nullptr || !node->is_number_integer())
    {
        return def;
    }
    return node->get<int>();
}

bool Config::getBool(const std::string& keyPath, bool def) const
{
    const nlohmann::json* node = find(keyPath);
    if (node == nullptr || !node->is_boolean())
    {
        return def;
    }
    return node->get<bool>();
}

} // namespace check
