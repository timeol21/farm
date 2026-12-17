#include "common/paths/paths.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <algorithm>

namespace check
{

namespace
{

std::string g_root;
bool        g_ready = false;

std::string dirName(const std::string& path)
{
    const std::string::size_type pos = path.find_last_of('/');
    if (pos == std::string::npos)
    {
        return ".";
    }
    if (pos == 0)
    {
        return "/";
    }
    return path.substr(0, pos);
}

bool isDir(const std::string& path)
{
    struct stat st;
    if (::stat(path.c_str(), &st) != 0)
    {
        return false;
    }
    return S_ISDIR(st.st_mode);
}

bool isFile(const std::string& path)
{
    struct stat st;
    if (::stat(path.c_str(), &st) != 0)
    {
        return false;
    }
    return S_ISREG(st.st_mode);
}

/*
    从可执行文件所在目录逐级上溯，找到含 config/system.json 的目录作为项目根。
    这样 build/、build-asan/、build-debug/ 等任意构建目录下运行都能正确定位；
    目录名不再参与判断，只认"里面有 config/system.json"这一事实。
*/
std::string findProjectRoot(const std::string& startDir)
{
    std::string cur = startDir;
    for (int depth = 0; depth < 5; ++depth)
    {
        if (isFile(cur + "/config/system.json"))
        {
            return cur;
        }
        const std::string up = dirName(cur);
        if (up == cur)
        {
            break;
        }
        cur = up;
    }
    return std::string();
}

// 递归删除目录（仅用于 photo 下的小时分区，路径由本模块自行拼出）
bool removeTree(const std::string& path)
{
    DIR* dir = ::opendir(path.c_str());
    if (dir == nullptr)
    {
        return false;
    }

    bool ok = true;
    struct dirent* entry = nullptr;
    while ((entry = ::readdir(dir)) != nullptr)
    {
        const std::string name = entry->d_name;
        if (name == "." || name == "..")
        {
            continue;
        }

        const std::string child = path + "/" + name;
        struct stat st;
        if (::lstat(child.c_str(), &st) != 0)
        {
            continue;
        }

        if (S_ISDIR(st.st_mode))
        {
            if (!removeTree(child))
            {
                ok = false;
            }
        }
        else if (::unlink(child.c_str()) != 0)
        {
            ok = false;
        }
    }
    ::closedir(dir);

    if (ok && ::rmdir(path.c_str()) != 0)
    {
        ok = false;
    }
    return ok;
}

} // namespace

bool Paths::init(const std::string& rootOverride)
{
    if (!rootOverride.empty())
    {
        g_root  = rootOverride;
        g_ready = isDir(g_root);
        return g_ready;
    }

    char buf[4096];
    const ssize_t n = ::readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n <= 0)
    {
        g_ready = false;
        return false;
    }
    buf[n] = '\0';

    std::string exeDir = dirName(std::string(buf));

    // 1) 优先按 config/system.json 的存在性上溯定位，不依赖目录名
    const std::string found = findProjectRoot(exeDir);
    if (!found.empty())
    {
        g_root  = found;
        g_ready = true;
        return true;
    }

    // 2) 兜底：在 build*/ 下运行时取上一级（老规则，仅当上溯未命中）
    const std::string::size_type slash = exeDir.find_last_of('/');
    const std::string base = (slash == std::string::npos) ? exeDir : exeDir.substr(slash + 1);
    if (base.size() >= 5 && base.compare(0, 5, "build") == 0)
    {
        exeDir = dirName(exeDir);
    }

    g_root  = exeDir;
    g_ready = true;
    return true;
}

const std::string& Paths::root()
{
    return g_root;
}

bool Paths::ready()
{
    return g_ready;
}

std::string Paths::resolve(const std::string& path)
{
    if (path.empty())
    {
        return g_root;
    }
    if (path[0] == '/')
    {
        return path;
    }
    if (g_root.empty())
    {
        return path;
    }
    return g_root + "/" + path;
}

bool Paths::makeDirs(const std::string& absPath)
{
    if (absPath.empty())
    {
        return false;
    }
    if (isDir(absPath))
    {
        return true;
    }

    std::string cur;
    std::string::size_type i = 0;
    if (absPath[0] == '/')
    {
        cur = "/";
        i   = 1;
    }

    while (i <= absPath.size())
    {
        const std::string::size_type pos = absPath.find('/', i);
        const std::string seg = absPath.substr(i, pos == std::string::npos
                                                     ? std::string::npos
                                                     : pos - i);
        if (!seg.empty())
        {
            if (!cur.empty() && cur != "/")
            {
                cur += "/";
            }
            cur += seg;

            if (::mkdir(cur.c_str(), 0755) != 0 && errno != EEXIST)
            {
                return false;
            }
        }

        if (pos == std::string::npos)
        {
            break;
        }
        i = pos + 1;
    }

    return isDir(absPath);
}

std::string Paths::hourStamp(std::time_t t)
{
    if (t == 0)
    {
        t = std::time(nullptr);
    }
    struct tm tmv;
    ::localtime_r(&t, &tmv);

    char buf[32];
    ::snprintf(buf, sizeof(buf), "%04d%02d%02d_%02d",
               tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour);
    return std::string(buf);
}

std::time_t Paths::parseHourStamp(const std::string& name)
{
    if (name.size() != 11 || name[8] != '_')
    {
        return 0;
    }
    for (int i = 0; i < 11; ++i)
    {
        if (i == 8)
        {
            continue;
        }
        if (name[i] < '0' || name[i] > '9')
        {
            return 0;
        }
    }

    struct tm tmv;
    ::memset(&tmv, 0, sizeof(tmv));
    tmv.tm_year = std::atoi(name.substr(0, 4).c_str()) - 1900;
    tmv.tm_mon  = std::atoi(name.substr(4, 2).c_str()) - 1;
    tmv.tm_mday = std::atoi(name.substr(6, 2).c_str());
    tmv.tm_hour = std::atoi(name.substr(9, 2).c_str());
    tmv.tm_isdst = -1;

    return ::mktime(&tmv);
}

std::string Paths::hourlyDir(const std::string& relBase,
                             const std::string& camera,
                             std::time_t        t)
{
    return resolve(relBase) + "/" + camera + "/" + hourStamp(t);
}

std::string Paths::ensureHourlyDir(const std::string& relBase,
                                   const std::string& camera,
                                   std::time_t        t)
{
    const std::string dir = hourlyDir(relBase, camera, t);
    if (!makeDirs(dir))
    {
        return std::string();
    }
    return dir;
}

std::vector<std::string> Paths::listHourlyDirs(const std::string& relBase,
                                               const std::string& camera)
{
    std::vector<std::string> out;

    const std::string camDir = resolve(relBase) + "/" + camera;
    DIR* dir = ::opendir(camDir.c_str());
    if (dir == nullptr)
    {
        return out;
    }

    struct dirent* entry = nullptr;
    while ((entry = ::readdir(dir)) != nullptr)
    {
        const std::string name = entry->d_name;
        if (parseHourStamp(name) == 0)
        {
            continue;
        }
        if (!isDir(camDir + "/" + name))
        {
            continue;
        }
        out.push_back(name);
    }
    ::closedir(dir);

    std::sort(out.begin(), out.end());
    return out;
}

int Paths::purgeExpired(const std::string& relBase,
                        int                retentionHours,
                        const std::vector<std::string>& cameras)
{
    if (retentionHours <= 0)
    {
        return 0;
    }

    const std::time_t now      = std::time(nullptr);
    const long        keepSecs = (long)retentionHours * 3600L;
    int               removed  = 0;

    for (size_t i = 0; i < cameras.size(); ++i)
    {
        const std::string camDir = resolve(relBase) + "/" + cameras[i];
        const std::vector<std::string> stamps = listHourlyDirs(relBase, cameras[i]);

        for (size_t k = 0; k < stamps.size(); ++k)
        {
            const std::time_t stamp = parseHourStamp(stamps[k]);
            if (stamp == 0)
            {
                continue;
            }
            if ((long)(now - stamp) <= keepSecs)
            {
                continue;
            }
            if (removeTree(camDir + "/" + stamps[k]))
            {
                ++removed;
            }
        }
    }

    return removed;
}

std::string Paths::firstFileWithExt(const std::string& absDir,
                                    const std::vector<std::string>& exts)
{
    DIR* dir = ::opendir(absDir.c_str());
    if (dir == nullptr)
    {
        return std::string();
    }

    std::string found;
    struct dirent* entry = nullptr;
    while ((entry = ::readdir(dir)) != nullptr)
    {
        const std::string name = entry->d_name;
        if (name == "." || name == "..")
        {
            continue;
        }
        const std::string e = ext(name);
        for (size_t i = 0; i < exts.size(); ++i)
        {
            if (e == exts[i])
            {
                found = absDir + "/" + name;
                break;
            }
        }
        if (!found.empty())
        {
            break;
        }
    }
    ::closedir(dir);

    return found;
}

std::string Paths::stem(const std::string& filename)
{
    const std::string::size_type pos = filename.find_last_of('.');
    if (pos == std::string::npos || pos == 0)
    {
        return filename;
    }
    return filename.substr(0, pos);
}

std::string Paths::ext(const std::string& filename)
{
    const std::string::size_type pos = filename.find_last_of('.');
    if (pos == std::string::npos || pos == 0)
    {
        return std::string();
    }
    return filename.substr(pos);
}

} // namespace check
