#include "business_layer/ai_service.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <vector>

#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

#include "common/config/config_manager.h"
#include "common/log/logger.h"
#include "common/paths/paths.h"
#include "nlohmann/json.hpp"

namespace check
{

namespace
{
// demo 固定把结果图写到 cwd 下的 out.png，串行调用即可；加锁防多线程误用
std::mutex g_inferMutex;

const int kMaxOutputBytes = 64 * 1024;

bool fileExists(const std::string& path)
{
    struct stat st;
    return ::stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

bool dirExists(const std::string& path)
{
    struct stat st;
    return ::stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

// "./model/x.rknn" → "model/x.rknn"
std::string stripDotSlash(const std::string& path)
{
    if (path.size() >= 2 && path[0] == '.' && path[1] == '/')
    {
        return path.substr(2);
    }
    return path;
}

bool readWholeTextFile(const std::string& path, std::string& out)
{
    std::ifstream ifs(path.c_str(), std::ios::in | std::ios::binary);
    if (!ifs.is_open())
    {
        return false;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    out = oss.str();
    return true;
}

/*
    机位名：从原图绝对路径中取 <raw_dir>/ 之后的第一段目录名。
        <raw_dir>/front/20261128_21/x.jpg  → "front"
        <old_dir>/xxx.jpg                  → ""（历史图片没有机位，走全局默认）
    8 个固定机位（photo/raw 下的一级目录）：
        front / back / top_front / top_rear / left_front / left_rear / right_front / right_rear
*/
std::string positionOf(const std::string& imagePath, const std::string& rawDir)
{
    if (imagePath.empty() || rawDir.empty())
    {
        return std::string();
    }
    std::string prefix = rawDir;
    while (!prefix.empty() && prefix[prefix.size() - 1] == '/')
    {
        prefix.erase(prefix.size() - 1);
    }
    if (imagePath.compare(0, prefix.size(), prefix) != 0)
    {
        return std::string();
    }
    if (imagePath.size() <= prefix.size() || imagePath[prefix.size()] != '/')
    {
        return std::string();
    }
    const std::string rest  = imagePath.substr(prefix.size() + 1);
    const std::string::size_type slash = rest.find('/');
    if (slash == std::string::npos)
    {
        return std::string();
    }
    return rest.substr(0, slash);
}

/*
    解析策略 JSON 里的相对路径（如 "models/yolov8_fp_no.rknn"）：
      绝对路径 → 原样
      相对路径 → 先按项目根（Paths::resolve），再按 workDir（兼容 "./model/x.rknn"）
    返回空串表示找不到文件（调用方决定报错还是退回默认）。
*/
std::string resolveExistingPath(const std::string& rel, const std::string& workDir)
{
    if (rel.empty())
    {
        return std::string();
    }
    if (rel[0] == '/')
    {
        return fileExists(rel) ? rel : std::string();
    }
    std::string cand = Paths::resolve(rel);
    if (fileExists(cand))
    {
        return cand;
    }
    cand = workDir + "/" + stripDotSlash(rel);
    if (fileExists(cand))
    {
        return cand;
    }
    return std::string();
}

std::string fileNameOf(const std::string& path)
{
    const std::string::size_type slash = path.find_last_of('/');
    return (slash == std::string::npos) ? path : path.substr(slash + 1);
}

// 列目录（跳过 . 和 ..），升序返回，保证搜索结果稳定
std::vector<std::string> listNames(const std::string& dir)
{
    std::vector<std::string> names;

    DIR* dp = ::opendir(dir.c_str());
    if (dp == nullptr)
    {
        return names;
    }

    struct dirent* ent = nullptr;
    while ((ent = ::readdir(dp)) != nullptr)
    {
        const std::string name = ent->d_name;
        if (name == "." || name == "..")
        {
            continue;
        }
        names.push_back(name);
    }
    ::closedir(dp);

    std::sort(names.begin(), names.end());
    return names;
}

/*
    目录改名兜底：在 <root>/third_party/<任意>/install/<arch>/<任意>/ 下，
    按"可执行文件 + 同名模型"两个条件找推理程序目录。

    场景：配置里写的是 third_party/rknn_model_zoo/install/.../rknn_yolov8_demo，
    但该目录被人改成了别的名字。此时不要求改配置，直接搜回来。
    搜索层级固定（不递归到底），2.5G 的工程也是毫秒级。

    为什么不只按 exe 名匹配：同一台板子上可能存在多份同结构 zoo（历史上就出现过
    旧 zoo 里也有一份 rknn_yolov8_demo），只按 exe 名会命中错的那份。
    因此要求候选目录同时含有配置里指定的模型文件，并在调用方再做一次能力探测。
*/
std::vector<std::string> findDemoWorkDirs(const std::string& exeName,
                                          const std::string& modelRel)
{
    std::vector<std::string> hits;

    const std::string tpRoot = Paths::root() + "/third_party";
    const std::vector<std::string> vendors = listNames(tpRoot);

    for (size_t i = 0; i < vendors.size(); ++i)
    {
        const std::string installDir = tpRoot + "/" + vendors[i] + "/install";
        if (!dirExists(installDir))
        {
            continue;
        }

        const std::vector<std::string> archs = listNames(installDir);
        for (size_t j = 0; j < archs.size(); ++j)
        {
            const std::string archDir = installDir + "/" + archs[j];
            if (!dirExists(archDir))
            {
                continue;
            }

            const std::vector<std::string> demos = listNames(archDir);
            for (size_t k = 0; k < demos.size(); ++k)
            {
                const std::string demoDir = archDir + "/" + demos[k];
                if (!fileExists(demoDir + "/" + exeName))
                {
                    continue;
                }
                if (!modelRel.empty() && !fileExists(demoDir + "/" + modelRel))
                {
                    continue;
                }
                hits.push_back(demoDir);
            }
        }
    }
    return hits;
}

// 模型名兜底：<workDir>/model 下只有一个 .rknn 时直接用它，多于一个则不猜
std::string findOnlyRknn(const std::string& workDir)
{
    const std::string modelDir = workDir + "/model";
    const std::vector<std::string> names = listNames(modelDir);

    std::string hit;
    int         count = 0;
    for (size_t i = 0; i < names.size(); ++i)
    {
        const std::string::size_type dot = names[i].find_last_of('.');
        if (dot == std::string::npos)
        {
            continue;
        }
        if (names[i].compare(dot, std::string::npos, ".rknn") != 0)
        {
            continue;
        }
        ++count;
        hit = names[i];
    }

    if (count != 1 || hit.empty())
    {
        return std::string();
    }
    return modelDir + "/" + hit;
}

// 读全部输出（合并 stderr），超时则 kill 子进程
int runShell(const std::string& command, std::string& output, int timeoutMs)
{
    int pipefd[2];
    if (::pipe(pipefd) != 0)
    {
        return -1;
    }

    const pid_t pid = ::fork();
    if (pid < 0)
    {
        ::close(pipefd[0]);
        ::close(pipefd[1]);
        return -1;
    }

    if (pid == 0)
    {
        // 子进程：stdout/stderr 都进管道
        ::dup2(pipefd[1], STDOUT_FILENO);
        ::dup2(pipefd[1], STDERR_FILENO);
        ::close(pipefd[0]);
        ::close(pipefd[1]);
        ::execl("/bin/sh", "sh", "-c", command.c_str(), (char*)nullptr);
        ::_exit(127);
    }

    ::close(pipefd[1]);

    const std::chrono::steady_clock::time_point deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);

    bool timedOut = false;
    char buf[4096];
    while (true)
    {
        const std::chrono::milliseconds left =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline - std::chrono::steady_clock::now());
        if (left.count() <= 0)
        {
            timedOut = true;
            break;
        }

        struct pollfd pfd;
        pfd.fd     = pipefd[0];
        pfd.events = POLLIN;
        const int pr = ::poll(&pfd, 1, (int)left.count());
        if (pr < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }
            break;
        }
        if (pr == 0)
        {
            timedOut = true;
            break;
        }

        const ssize_t n = ::read(pipefd[0], buf, sizeof(buf));
        if (n > 0)
        {
            if ((int)output.size() < kMaxOutputBytes)
            {
                output.append(buf, (size_t)n);
            }
            continue;
        }
        break;   // 0 = 子进程关闭管道
    }

    ::close(pipefd[0]);

    if (timedOut)
    {
        ::kill(pid, SIGKILL);
    }

    int status = 0;
    ::waitpid(pid, &status, 0);

    if (timedOut)
    {
        LOG_ERROR("[AI] 推理进程超时（%d ms），已强制结束", timeoutMs);
        return -2;
    }
    if (WIFEXITED(status))
    {
        return WEXITSTATUS(status);
    }
    return -3;
}

bool startsWith(const std::string& text, const std::string& prefix)
{
    return text.size() >= prefix.size() &&
           text.compare(0, prefix.size(), prefix) == 0;
}

/*
    能力探测：判断某个 demo 是不是"打了双结果图 + 标签策略补丁"的那一版。

    背景：同一台板子上可能并存多份同结构 zoo，其中旧 zoo 里的 rknn_yolov8_demo
    是**上游原厂版**——只接受 `<model> <image>` 两个参数，传 4 个会打印用法并退出。

    为什么不"跑一次试试"：喂不存在的图片会让 demo 崩溃（实测 SIGSEGV），
    stdout 是块缓冲、崩溃时内容丢失，探测结果不可信；喂真实图片又要跑满一次推理。
    改为直接扫二进制里的特征字符串——补丁版必然含 "[policy]" 与 "out_defect."
    两个字面量，原厂版没有。读 1MB 文件，微秒级，无副作用。
*/
bool binaryContains(const std::string& path, const std::string& needle)
{
    FILE* fp = ::fopen(path.c_str(), "rb");
    if (fp == nullptr)
    {
        return false;
    }

    std::string data;
    char        buf[64 * 1024];
    size_t      n = 0;
    while ((n = ::fread(buf, 1, sizeof(buf), fp)) > 0)
    {
        data.append(buf, n);
    }
    ::fclose(fp);

    return data.find(needle) != std::string::npos;
}

bool supportsPolicyArg(const std::string& exePath)
{
    return binaryContains(exePath, "[policy]") && binaryContains(exePath, "out_defect.");
}

std::string parentDir(const std::string& path)
{
    const std::string::size_type pos = path.find_last_of('/');
    if (pos == std::string::npos)
    {
        return std::string();
    }
    return path.substr(0, pos);
}

std::string replaceExt(const std::string& path, const std::string& newExt)
{
    const std::string::size_type slash = path.find_last_of('/');
    const std::string::size_type dot   = path.find_last_of('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash))
    {
        return path + "." + newExt;
    }
    return path.substr(0, dot) + "." + newExt;
}

/*
    把"输入图绝对路径"换算成归档用的逻辑相对路径（以 / 开头）：

        <rawDir>/<相机>/<小时>/x.jpg   →  /<相机>/<小时>/x.jpg
        <oldDir>/<子目录...>/x.jpg     →  /old/<子目录...>/x.jpg

    两种根都不是时返回空串，调用方走 /misc 兜底。
    这样 --capture（真实相机）与 --infer（历史图片）共用同一套归档规则：
    真实相机的目标路径与改造前逐字节一致，历史图片则统一落在 old/ 下，
    不会与相机产出混在一起，也不会被按小时清理误删。
*/
std::string logicalRelPath(const std::string& inputImage,
                           const std::string& rawDir,
                           const std::string& oldDir)
{
    if (inputImage.empty())
    {
        return std::string();
    }
    // 先判 rawDir：raw 与 old 若被配成嵌套关系，相机产物优先
    if (!rawDir.empty() && startsWith(inputImage, rawDir + "/"))
    {
        return inputImage.substr(rawDir.size());
    }
    if (!oldDir.empty() && startsWith(inputImage, oldDir + "/"))
    {
        return "/old" + inputImage.substr(oldDir.size());
    }
    return std::string();
}

std::string baseName(const std::string& path)
{
    const std::string::size_type pos = path.find_last_of('/');
    return (pos == std::string::npos) ? path : path.substr(pos + 1);
}

std::string currentStamp()
{
    struct timeval tv;
    ::gettimeofday(&tv, nullptr);
    struct tm tmValue;
    ::localtime_r(&tv.tv_sec, &tmValue);

    char buf[32] = {0};
    ::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tmValue);

    char out[40] = {0};
    ::snprintf(out, sizeof(out), "%s.%03d", buf, (int)(tv.tv_usec / 1000));
    return std::string(out);
}

/*
    从图片文件名里取时间点：20261120_211837_713_cam_front.jpg
                              → "2026-11-20 21:18:37.713"
    取不到就返回 false，由调用方退化为当前时间。
*/
bool stampFromFilename(const std::string& path, std::string& out)
{
    const std::string name = baseName(path);
    if (name.size() < 19)
    {
        return false;
    }
    if (name[8] != '_' || name[15] != '_')
    {
        return false;
    }
    for (size_t i = 0; i < 19; ++i)
    {
        if (i == 8 || i == 15)
        {
            continue;
        }
        if (name[i] < '0' || name[i] > '9')
        {
            return false;
        }
    }

    out  = name.substr(0, 4) + "-" + name.substr(4, 2) + "-" + name.substr(6, 2);
    out += " ";
    out += name.substr(9, 2) + ":" + name.substr(11, 2) + ":" + name.substr(13, 2);
    out += ".";
    out += name.substr(16, 3);
    return true;
}
} // namespace

bool AiService::checkEngine()
{
    if (ready_)
    {
        return true;
    }

    const Config& aiCfg = ConfigManager::instance().ai();
    if (!aiCfg.getBool("engine.enabled", true))
    {
        LOG_WARN("[AI] engine.enabled=false，推理通道关闭");
        return false;
    }

    /* ---- 1) 按配置解析（相对路径一律相对项目根，项目改名/搬迁不用改配置）---- */
    std::string workDir = Paths::resolve(aiCfg.getString("engine.work_dir", ""));
    const std::string exe   = stripDotSlash(aiCfg.getString("engine.executable",
                                                           "./rknn_yolov5_demo"));
    const std::string model = stripDotSlash(aiCfg.getString("model.path",
                                                            "./model/yolov5_fp.rknn"));

    std::string exePath   = workDir + "/" + exe;
    std::string modelPath = workDir + "/" + model;

    const std::string policyPath = Paths::resolve(
        aiCfg.getString("io.defect_policy", "config/defect_policy.json"));

    /* ---- 2) 目录被改名时，按"exe + 同名模型"搜回来，并做一次能力探测 ---- */
    if (!fileExists(exePath))
    {
        const std::vector<std::string> candidates =
            findDemoWorkDirs(fileNameOf(exe), model);

        std::string picked;
        for (size_t i = 0; i < candidates.size(); ++i)
        {
            const std::string candExe = candidates[i] + "/" + fileNameOf(exe);
            // 只采用"打了双图 + 策略补丁"的那一份，避免命中上游原厂版
            if (supportsPolicyArg(candExe))
            {
                picked = candidates[i];
                break;
            }
        }

        if (picked.empty() && !candidates.empty())
        {
            // 没有候选认策略参数：退而取第一个，但明确告警"客户图可能只有一张"
            picked = candidates[0];
            LOG_WARN("[AI] 兜底找到的推理程序不识别策略参数，客户图将退化为原厂单图输出：%s",
                     picked.c_str());
        }

        if (!picked.empty())
        {
            LOG_WARN("[AI] 配置的推理目录不存在（%s），已自动定位到：%s",
                     workDir.c_str(), picked.c_str());
            workDir   = picked;
            exePath   = workDir + "/" + fileNameOf(exe);
            modelPath = workDir + "/" + model;
        }
    }

    if (!fileExists(exePath))
    {
        LOG_ERROR("[AI] 推理程序缺失：%s（third_party 各子目录的 install 下也没找到同名程序）",
                  exePath.c_str());
        return false;
    }

    /* ---- 3) 模型解析 ----
        优先级：
          1) defect_policy.json 顶层 "model"（写到具体模型文件名；解析不到则告警并继续回退）
          2) ai.json 的 model.path（兼容旧配置）
          3) workDir/model 下唯一的 .rknn（目录/模型改名兜底）
        每个机位还可以在 positions.<机位>.model 里单独覆盖（detect() 里逐帧解析）。
    */
    {
        std::string policyText;
        if (readWholeTextFile(policyPath, policyText) && !policyText.empty())
        {
            try
            {
                const nlohmann::json pj = nlohmann::json::parse(policyText);
                if (pj.contains("model") && pj["model"].is_string())
                {
                    const std::string rel = pj["model"].get<std::string>();
                    const std::string resolved = resolveExistingPath(rel, workDir);
                    if (!resolved.empty())
                    {
                        if (resolved != modelPath)
                        {
                            LOG_INFO("[AI] 默认模型来自策略文件：%s", resolved.c_str());
                        }
                        modelPath = resolved;
                    }
                    else if (!rel.empty())
                    {
                        LOG_WARN("[AI] 策略里的模型不存在：%s（回退 ai.json / 唯一模型）", rel.c_str());
                    }
                }
            }
            catch (const std::exception& e)
            {
                LOG_WARN("[AI] 策略 JSON 解析失败：%s（%s）", policyPath.c_str(), e.what());
            }
        }

        if (!fileExists(modelPath))
        {
            const std::string only = findOnlyRknn(workDir);
            if (!only.empty())
            {
                LOG_WARN("[AI] 配置的模型不存在（%s），已改用目录内唯一的模型：%s",
                         modelPath.c_str(), only.c_str());
                modelPath = only;
            }
        }

        if (!fileExists(modelPath))
        {
            LOG_ERROR("[AI] 模型缺失：%s（策略与 model/ 下都没有可用的 .rknn）", modelPath.c_str());
            return false;
        }
    }

    /*
        标签策略缺失不阻止启动：推理程序会退化为"全部标有缺陷"，业务照常跑。
        但必须在这里告警——否则客户图行为变了，而主程序日志里一点线索都没有。
    */
    if (!fileExists(policyPath))
    {
        LOG_WARN("[AI] 标签策略缺失：%s，客户图将退化为「全部标有缺陷」", policyPath.c_str());
    }

    // 解析结果固化到成员：命令拼接只认这三个绝对路径，避免"日志说一套、执行另一套"
    workDir_   = workDir;
    exePath_   = exePath;
    modelPath_ = modelPath;

    ready_ = true;
    LOG_INFO("[AI] 推理通道就绪：%s（模型 %s）", exePath_.c_str(), modelPath_.c_str());
    return true;
}

bool AiService::ready()
{
    return checkEngine();
}

AiService::DetectResult AiService::detect(const Frame& frame)
{
    return detectImpl(frame, std::string(), -1);
}

AiService::DetectResult AiService::detectInDir(const Frame& frame,
                                               const std::string& runtimeDir,
                                               int slot)
{
    return detectImpl(frame, runtimeDir, slot);
}

AiService::DetectResult AiService::detectImpl(const Frame& frame,
                                              const std::string& runtimeDir,
                                              int slot)
{
    DetectResult result;
    result.label  = "NONE";
    result.detail = "{}";

    if (!checkEngine())
    {
        result.ok     = false;
        result.detail = "{\"error\":\"engine_not_ready\"}";
        return result;
    }

    if (frame.data.empty() && frame.sourcePath.empty())
    {
        result.ok     = false;
        result.detail = "{\"error\":\"empty_frame\"}";
        LOG_ERROR("[AI] 收到空帧，无法识别");
        return result;
    }

    const Config& aiCfg = ConfigManager::instance().ai();

    // 相机已经把原图落盘，优先直接用；没有就补写临时文件
    std::string inputPath = frame.sourcePath;
    bool        tempInput = false;
    if (inputPath.empty() || !fileExists(inputPath))
    {
        inputPath = writeTempImage(frame);
        tempInput = true;
    }
    if (inputPath.empty())
    {
        result.ok     = false;
        result.detail = "{\"error\":\"write_temp_failed\"}";
        return result;
    }

    /*
        路径一律用 checkEngine() 解析出来的绝对路径（workDir_ / exePath_ / modelPath_），
        不再重新读配置：这样"目录被改名后自动找回"的结果才真正作用到执行上。
    */
    const std::string ldPath  = aiCfg.getString("engine.ld_library_path", "./lib");
    const int         timeout = aiCfg.getInt("engine.timeout_ms", 8000);

    // 标签策略：决定哪些类在客户图上画"有缺陷"、哪些不画。相对路径按项目根解析
    const std::string policyPath = Paths::resolve(
        aiCfg.getString("io.defect_policy", "config/defect_policy.json"));

    // 机位：<raw_dir>/<机位>/<小时>/<图> 的第一段目录名（历史图 old_photo 没有机位）
    const std::string rawDir   = Paths::resolve(aiCfg.getString("io.raw_dir", "photo/raw"));
    const std::string position = positionOf(frame.sourcePath, rawDir);

    /*
        每帧解析策略：
          - 顶层 model/labels/defect_labels/ok_labels/unknown/min_conf 为全局默认；
          - positions.<机位> 可逐项覆盖（每机位两份名单 + 可选自己的模型/标签文件）；
          - demo 的标签策略解析器只认平铺字段，所以这里按机位合成一份临时扁平策略再喂给它；
          - 机位没有单独配置（或历史图片无目录）→ 沿用全局默认，行为与旧版一致。
    */
    std::string modelForFrame  = modelPath_;
    std::string labelsForFrame;   // 空 = 用 demo 默认 ./model/coco_80_labels_list.txt
    std::string flatPolicyText;   // 非空 = 写到临时文件后作为 argv[3]
    std::string appliedPolicy  = policyPath;
    size_t      policyDefCount = 0;
    size_t      policyOkCount  = 0;
    std::vector<std::string> regionNames;   // 与 regions 数组下标对齐（0 起），用于结果文本回显区域名

    {
        std::string policyText;
        if (readWholeTextFile(policyPath, policyText) && !policyText.empty())
        {
            try
            {
                const nlohmann::json pj = nlohmann::json::parse(policyText);

                const nlohmann::json* pos = nullptr;
                if (!position.empty() && pj.contains("positions") && pj["positions"].is_object())
                {
                    nlohmann::json::const_iterator it = pj["positions"].find(position);
                    if (it != pj["positions"].end() && it->is_object())
                    {
                        pos = &(*it);
                    }
                }

                // ---- 合成扁平策略（demo 只认平铺字段）----
                nlohmann::json flat = nlohmann::json::object();
                for (const char* key : {"defect_labels", "ok_labels"})
                {
                    if (pos != nullptr && pos->contains(key) && (*pos)[key].is_array())
                    {
                        flat[key] = (*pos)[key];
                    }
                    else if (pj.contains(key) && pj[key].is_array())
                    {
                        flat[key] = pj[key];
                    }
                    else
                    {
                        flat[key] = nlohmann::json::array();
                    }
                }

                std::string unknown = "skip";
                if (pos != nullptr && pos->contains("unknown") && (*pos)["unknown"].is_string())
                {
                    unknown = (*pos)["unknown"].get<std::string>();
                }
                else if (pj.contains("unknown") && pj["unknown"].is_string())
                {
                    unknown = pj["unknown"].get<std::string>();
                }
                flat["unknown"] = unknown;

                for (const char* key : {"min_confidence_defect", "min_confidence_result"})
                {
                    double val = 0.0;
                    if (pos != nullptr && pos->contains(key) && (*pos)[key].is_number())
                    {
                        val = (*pos)[key].get<double>();
                    }
                    else if (pj.contains(key) && pj[key].is_number())
                    {
                        val = pj[key].get<double>();
                    }
                    flat[key] = val;
                }
                // ---- 区域（ROI）规则：positions.<机位>.regions 优先，其次顶层 regions；无则空数组 ----
                // 区域 rect 使用原图宽高百分比 [x1,y1,x2,y2]（0~100），demo 端按框中心点匹配。
                nlohmann::json regions = nlohmann::json::array();
                if (pos != nullptr && pos->contains("regions") && (*pos)["regions"].is_array())
                {
                    regions = (*pos)["regions"];
                }
                else if (pj.contains("regions") && pj["regions"].is_array())
                {
                    regions = pj["regions"];
                }
                flat["regions"] = regions;
                for (size_t ri = 0; ri < regions.size(); ++ri)
                {
                    std::string rname = "R" + std::to_string(ri + 1);
                    if (regions[ri].is_object() && regions[ri].contains("name") &&
                        regions[ri]["name"].is_string() &&
                        !regions[ri]["name"].get<std::string>().empty())
                    {
                        rname = regions[ri]["name"].get<std::string>();
                    }
                    regionNames.push_back(rname);
                }

                // ---- 中文标注文字（label_texts）：顶层为底，positions.<机位>.label_texts 逐标签覆盖 ----
                // 区域级 label_texts 原样留在 regions[i] 里，demo 端优先用区域级，再回退这里。
                nlohmann::json labelTexts = nlohmann::json::object();
                if (pj.contains("label_texts") && pj["label_texts"].is_object())
                {
                    labelTexts = pj["label_texts"];
                }
                if (pos != nullptr && pos->contains("label_texts") && (*pos)["label_texts"].is_object())
                {
                    const nlohmann::json& pt = (*pos)["label_texts"];
                    for (nlohmann::json::const_iterator it = pt.begin(); it != pt.end(); ++it)
                    {
                        labelTexts[it.key()] = it.value();
                    }
                }
                flat["label_texts"] = labelTexts;

                flatPolicyText = flat.dump(2);
                policyDefCount = flat["defect_labels"].size();
                policyOkCount  = flat["ok_labels"].size();

                // ---- 模型 / 标签文件：机位覆盖 > 顶层 > ai.json 默认 ----
                std::string modelRel;
                std::string labelsRel;
                if (pos != nullptr && pos->contains("model") && (*pos)["model"].is_string())
                {
                    modelRel = (*pos)["model"].get<std::string>();
                }
                else if (pj.contains("model") && pj["model"].is_string())
                {
                    modelRel = pj["model"].get<std::string>();
                }
                if (pos != nullptr && pos->contains("labels") && (*pos)["labels"].is_string())
                {
                    labelsRel = (*pos)["labels"].get<std::string>();
                }
                else if (pj.contains("labels") && pj["labels"].is_string())
                {
                    labelsRel = pj["labels"].get<std::string>();
                }

                if (!modelRel.empty())
                {
                    const std::string resolved = resolveExistingPath(modelRel, workDir_);
                    if (resolved.empty())
                    {
                        result.ok    = false;
                        result.count = 0;
                        nlohmann::json err;
                        err["error"]    = "model_not_found";
                        err["position"] = position;
                        err["model"]    = modelRel;
                        result.detail = err.dump();
                        LOG_ERROR("[AI] 策略指定的模型不存在（机位 %s）：%s",
                                  position.empty() ? "(default)" : position.c_str(), modelRel.c_str());
                        return result;
                    }
                    modelForFrame = resolved;
                }

                if (!labelsRel.empty())
                {
                    const std::string resolvedLabels = resolveExistingPath(labelsRel, workDir_);
                    if (!resolvedLabels.empty())
                    {
                        labelsForFrame = resolvedLabels;
                    }
                    else
                    {
                        LOG_WARN("[AI] 策略指定的标签文件不存在：%s（退回 demo 默认 labels）",
                                 labelsRel.c_str());
                    }
                }
            }
            catch (const std::exception& e)
            {
                LOG_WARN("[AI] 策略解析失败：%s（%s），退回 demo 直接读原文件",
                         policyPath.c_str(), e.what());
            }
        }
    }

    /*
        批量并行模式：runtimeDir 由 BusinessLayer 为每个 worker 单独创建。
        多个 demo 进程的 cwd 必须互不相同，否则 out.jpg / out_defect.jpg 会互相覆盖；
        同时 LD_LIBRARY_PATH 用绝对路径，避免它随 cwd 变化找不到库。
    */
    const bool        parallelSlot = !runtimeDir.empty();
    const std::string runCwd       = parallelSlot ? runtimeDir : workDir_;

    /*
        输出图片格式、JPEG 质量与客户图字号（config/ai.json → io）：
          io.result_format        调试图（类别名+置信度）：png 或 jpg（兼容 jpeg），默认 jpg
          io.result_defect_format 客户图（缺陷框+中文标注）：png 或 jpg，默认 jpg
          io.result_jpeg_quality / io.result_defect_jpeg_quality  JPEG 质量 1~100（默认 100）
          io.result_defect_font_size  客户图中文单字像素高度（默认 0=自动；16~512，建议 32 的倍数）
        格式只影响扩展名与编码器：输出 out.<fmt> / out_defect.<fmt>，归档到
        photo/result/...<原图名>.<fmt> 与 photo/result_defect/...<原图名>.<fmt>。
    */
    auto normalizeImgFmt = [](const std::string& v) -> std::string {
        std::string f = v;
        for (size_t i = 0; i < f.size(); ++i)
        {
            if (f[i] >= 'A' && f[i] <= 'Z') f[i] = (char)(f[i] - 'A' + 'a');
        }
        if (f == "jpg" || f == "jpeg") return std::string("jpg");
        if (f == "png") return std::string("png");
        return std::string();
    };
    auto clampInt = [](int v, int lo, int hi) -> int {
        if (v < lo) return lo;
        if (v > hi) return hi;
        return v;
    };
    const std::string rawResultFmt = aiCfg.getString("io.result_format", "jpg");
    const std::string rawDefectFmt = aiCfg.getString("io.result_defect_format", "jpg");
    std::string resultFormat = normalizeImgFmt(rawResultFmt);
    if (resultFormat.empty())
    {
        LOG_WARN("[AI] io.result_format=%s 不合法（仅支持 png/jpg），回退 jpg",
                 rawResultFmt.c_str());
        resultFormat = "jpg";
    }
    std::string defectFormat = normalizeImgFmt(rawDefectFmt);
    if (defectFormat.empty())
    {
        LOG_WARN("[AI] io.result_defect_format=%s 不合法（仅支持 png/jpg），回退 jpg",
                 rawDefectFmt.c_str());
        defectFormat = "jpg";
    }
    const int resultJpegQ = clampInt(aiCfg.getInt("io.result_jpeg_quality", 100), 1, 100);
    const int defectJpegQ = clampInt(aiCfg.getInt("io.result_defect_jpeg_quality", 100), 1, 100);
    int defectFontPx = clampInt(aiCfg.getInt("io.result_defect_font_size", 0), 0, 512);
    if (defectFontPx > 0 && defectFontPx < 16)
    {
        defectFontPx = 16;
    }

    // 先删掉上一轮的结果图，避免把旧图当本轮结果
    //   out.<result_format>        类别名 + 置信度
    //   out_defect.<defect_format> 缺陷框 + 中文标注（给客户看）
    const std::string outResult = runCwd + "/out." + resultFormat;
    const std::string outDefect = runCwd + "/out_defect." + defectFormat;
    ::unlink(outResult.c_str());
    ::unlink(outDefect.c_str());

    const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
    std::string output;
    int exitCode = 0;
    {
        // 单帧模式仍走全局串行锁；批量并行由 BusinessLayer 按 worker 隔离目录并发调用
        std::unique_lock<std::mutex> lock(g_inferMutex, std::defer_lock);
        if (!parallelSlot)
        {
            lock.lock();
        }

        std::string tmpPolicy = "/tmp/check_policy_" +
                                std::to_string((long long)::getpid()) + ".json";
        if (parallelSlot)
        {
            tmpPolicy = "/tmp/check_policy_" +
                        std::to_string((long long)::getpid()) +
                        "_w" + std::to_string(slot) + ".json";
        }
        if (!flatPolicyText.empty())
        {
            std::ofstream ofs(tmpPolicy.c_str(), std::ios::out | std::ios::trunc | std::ios::binary);
            if (ofs.is_open())
            {
                ofs << flatPolicyText;
                ofs.close();
                appliedPolicy = tmpPolicy;
            }
            else
            {
                LOG_WARN("[AI] 写临时策略失败：%s，退回原策略文件", tmpPolicy.c_str());
            }
        }

        std::string ldForCmd = ldPath;
        if (parallelSlot && !ldForCmd.empty() && ldForCmd[0] != '/')
        {
            ldForCmd = workDir_ + "/" + stripDotSlash(ldForCmd);
        }

        std::string command;
        command  = "cd '";
        command += runCwd;
        command += "' && CHECK_RESULT_FORMAT='";
        command += resultFormat;
        command += "' CHECK_RESULT_JPEG_QUALITY='";
        command += std::to_string(resultJpegQ);
        command += "' CHECK_DEFECT_FORMAT='";
        command += defectFormat;
        command += "' CHECK_DEFECT_JPEG_QUALITY='";
        command += std::to_string(defectJpegQ);
        command += "' CHECK_DEFECT_FONT_SIZE='";
        command += std::to_string(defectFontPx);
        command += "' LD_LIBRARY_PATH='";
        command += ldForCmd;
        command += "' '";
        command += exePath_;
        command += "' '";
        command += modelForFrame;
        command += "' '";
        command += inputPath;
        command += "' '";
        command += appliedPolicy;
        command += "'";
        if (!labelsForFrame.empty())
        {
            command += " '";
            command += labelsForFrame;
            command += "'";
        }
        command += " 2>&1";

        LOG_INFO("[AI] 推理配置：机位=%s 模型=%s 缺陷类=%zu 正常类=%zu 区域=%zu 策略=%s",
                 position.empty() ? "(default)" : position.c_str(),
                 fileNameOf(modelForFrame).c_str(), policyDefCount, policyOkCount,
                 regionNames.size(), appliedPolicy.c_str());
        LOG_INFO("[AI] 输出格式：调试图=%s(jpeg_q=%d) 客户图=%s(jpeg_q=%d font_px=%d%s)",
                 resultFormat.c_str(), resultJpegQ,
                 defectFormat.c_str(), defectJpegQ,
                 defectFontPx, defectFontPx == 0 ? "/自动" : "");
        exitCode = runShell(command, output, timeout);

        // 临时策略只给本次推理进程使用，跑完立即清理（批量下每个 worker 一份）
        if (!flatPolicyText.empty() && appliedPolicy != policyPath)
        {
            ::unlink(appliedPolicy.c_str());
        }
    }
    const long long costMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - begin).count();

    if (tempInput)
    {
        ::unlink(inputPath.c_str());
    }

    // ---- 解析 stdout：<label> @ (x1 y1 x2 y2) <conf> ----
    std::vector<nlohmann::json> boxes;
    std::string topLabel = "NONE";
    float       topScore = 0.0f;
    int         defectCount = 0;

    std::istringstream stream(output);
    std::string line;
    while (std::getline(stream, line))
    {
        char  label[64] = {0};
        int   x1 = 0, y1 = 0, x2 = 0, y2 = 0;
        float conf = 0.0f;

        if (::sscanf(line.c_str(), "%63s @ (%d %d %d %d) %f",
                     label, &x1, &y1, &x2, &y2, &conf) == 6)
        {
            // demo 新版本在行尾追加：defect=0|1 region=<区域序号，0=未命中>
            int         defectFlag  = 0;
            int         regionIndex = 0;
            const char* pDef = std::strstr(line.c_str(), "defect=");
            if (pDef != nullptr)
            {
                defectFlag = std::atoi(pDef + 7);
            }
            const char* pReg = std::strstr(line.c_str(), "region=");
            if (pReg != nullptr)
            {
                regionIndex = std::atoi(pReg + 7);
            }
            std::string regionName = "-";
            if (regionIndex >= 1 && (size_t)regionIndex <= regionNames.size())
            {
                regionName = regionNames[(size_t)regionIndex - 1];
            }
            if (defectFlag != 0)
            {
                ++defectCount;
            }

            std::string defectText = "-";
            const char* pText = std::strstr(line.c_str(), " text=");
            if (pText != nullptr)
            {
                pText += 6;
                const char* end = pText;
                while (*end != '\0' && *end != ' ' && *end != '\r' && *end != '\n')
                {
                    ++end;
                }
                if (end > pText)
                {
                    defectText.assign(pText, (size_t)(end - pText));
                }
            }

            nlohmann::json box;
            box["label"] = label;
            box["score"] = conf;
            box["x1"]    = x1;
            box["y1"]    = y1;
            box["x2"]    = x2;
            box["y2"]    = y2;
            box["defect"] = (defectFlag != 0);
            box["region_index"] = regionIndex;
            box["region"] = regionName;
            box["defect_text"] = defectText;
            boxes.push_back(box);

            if (conf > topScore)
            {
                topScore = conf;
                topLabel = label;
            }
        }
    }

    const bool ranOk = (exitCode == 0) && output.find("rknn_run") != std::string::npos;
    if (!ranOk)
    {
        result.ok     = false;
        result.count  = 0;
        result.detail = "{\"error\":\"infer_failed\"}";
        LOG_ERROR("[AI] 推理失败 exit=%d，输出尾部：%s", exitCode,
                  output.size() > 200 ? output.substr(output.size() - 200).c_str() : output.c_str());
        return result;
    }

    result.ok    = true;
    result.count = (int)boxes.size();
    result.defectCount = defectCount;
    result.label = topLabel;
    result.score = topScore;

    // ---- 结果图归档（两张，同名不同目录，扩展名跟随配置格式）----
    //   1) photo/result/<相机>/<小时>/<同名>.<result_format>        类别名 + 置信度
    //   2) photo/result_defect/<相机>/<小时>/<同名>.<defect_format> 缺陷框 + 中文标注
    result.resultImage  = archiveResultImage(outResult, frame.sourcePath,
                                             "io.result_dir", "photo/result");
    result.resultDefect = archiveResultImage(outDefect, frame.sourcePath,
                                             "io.result_defect_dir", "photo/result_defect");

    nlohmann::json detail;
    detail["count"]        = result.count;
    detail["defect_count"] = result.defectCount;
    detail["top_label"]    = topLabel;
    detail["top_score"]    = topScore;
    detail["cost_ms"]      = costMs;
    detail["position"]     = position;
    detail["model"]        = modelForFrame;
    detail["labels"]       = labelsForFrame;
    detail["result_image"]        = result.resultImage;
    detail["result_defect_image"] = result.resultDefect;
    detail["boxes"]        = boxes;
    result.detail = detail.dump();

    // ---- 结果文本（暂存，将来入数据库时替换这里）----
    if (aiCfg.getBool("io.write_result_txt", true))
    {
        const std::string source = frame.sourcePath.empty() ? inputPath : frame.sourcePath;
        result.resultText = writeResultText(source, result, costMs);
    }

    LOG_INFO("[AI] 识别完成：%d 个目标 缺陷框=%d 最高=%s(%.2f) 用时=%lldms",
             result.count, result.defectCount, topLabel.c_str(), topScore, costMs);
    LOG_INFO("[AI] 结果图=%s",
             result.resultImage.empty() ? "-" : result.resultImage.c_str());
    LOG_INFO("[AI] 缺陷图=%s",
             result.resultDefect.empty() ? "-" : result.resultDefect.c_str());
    return result;
}

std::string AiService::writeResultText(const std::string& inputImage,
                                       const DetectResult& result,
                                       long long costMs) const
{
    const Config& aiCfg = ConfigManager::instance().ai();

    const std::string rawDir = Paths::resolve(aiCfg.getString("io.raw_dir", "photo/raw"));
    const std::string oldDir = Paths::resolve(aiCfg.getString("io.old_photo_dir",
                                                             "photo/old_photo"));
    const std::string txtDir = Paths::resolve(aiCfg.getString("io.result_txt_dir",
                                                             "photo/result_txt"));

    // 与原图同结构：<txtDir>/<相机>/<小时>/<同名>.txt 或 <txtDir>/old/<子目录>/<同名>.txt
    const std::string rel = logicalRelPath(inputImage, rawDir, oldDir);
    std::string target;
    if (!rel.empty())
    {
        target = txtDir + replaceExt(rel, "txt");
    }
    else
    {
        char name[96] = {0};
        ::snprintf(name, sizeof(name), "/misc/%d_%lld.txt",
                   (int)::getpid(), (long long)nowMs());
        target = txtDir + name;
    }

    const std::string dir = parentDir(target);
    if (!dir.empty())
    {
        Paths::makeDirs(dir);
    }

    std::string stamp;
    if (!stampFromFilename(inputImage, stamp))
    {
        stamp = currentStamp();
    }

    FILE* fp = ::fopen(target.c_str(), "w");
    if (fp == nullptr)
    {
        LOG_ERROR("[AI] 写结果文本失败：%s", target.c_str());
        return std::string();
    }

    ::fprintf(fp, "%s [INFO ] 图像: %s\n", stamp.c_str(), inputImage.c_str());
    ::fprintf(fp, "%s [INFO ] 检出: %d 个目标 最高=%s(%.3f) 用时=%lldms 缺陷框=%d\n",
              stamp.c_str(), result.count, result.label.c_str(), result.score, costMs,
              result.defectCount);

    try
    {
        const nlohmann::json detail = nlohmann::json::parse(result.detail);
        nlohmann::json::const_iterator boxes = detail.find("boxes");
        if (boxes != detail.end() && boxes->is_array())
        {
            int index = 0;
            for (nlohmann::json::const_iterator it = boxes->begin(); it != boxes->end(); ++it)
            {
                ++index;
                ::fprintf(fp, "%s [INFO ] 目标%d: %s @ (%d,%d)-(%d,%d) score=%.3f 缺陷=%s 区域=%s 标注=%s\n",
                          stamp.c_str(), index,
                          (*it).value("label", std::string("?")).c_str(),
                          (*it).value("x1", 0), (*it).value("y1", 0),
                          (*it).value("x2", 0), (*it).value("y2", 0),
                          (*it).value("score", 0.0f),
                          (*it).value("defect", false) ? "是" : "否",
                          (*it).value("region", std::string("-")).c_str(),
                          (*it).value("defect_text", std::string("-")).c_str());
            }
        }
    }
    catch (...)
    {
        // detail 解析失败不影响主流程，txt 里已有结论行
    }

    ::fclose(fp);

    LOG_INFO("[AI] 结果文本: %s", target.c_str());
    return target;
}

std::string AiService::writeTempImage(const Frame& frame) const
{
    char path[64] = {0};
    ::snprintf(path, sizeof(path), "/tmp/check_ai_%d.jpg", (int)::getpid());

    FILE* fp = ::fopen(path, "wb");
    if (fp == nullptr)
    {
        LOG_ERROR("[AI] 写临时图失败：%s", path);
        return std::string();
    }
    const size_t written = ::fwrite(frame.data.data(), 1, frame.data.size(), fp);
    ::fclose(fp);

    if (written != frame.data.size())
    {
        ::unlink(path);
        return std::string();
    }
    return std::string(path);
}

std::string AiService::archiveResultImage(const std::string& sourceImage,
                                          const std::string& inputImage,
                                          const std::string& dirKey,
                                          const std::string& dirDefault) const
{
    if (sourceImage.empty() || !fileExists(sourceImage))
    {
        LOG_WARN("[AI] 未找到结果图 %s（推理程序未产出该文件）", sourceImage.c_str());
        return std::string();
    }

    const Config& aiCfg    = ConfigManager::instance().ai();
    const std::string rawDir    = Paths::resolve(aiCfg.getString("io.raw_dir", "photo/raw"));
    const std::string oldDir    = Paths::resolve(aiCfg.getString("io.old_photo_dir",
                                                                "photo/old_photo"));
    const std::string resultDir = Paths::resolve(aiCfg.getString(dirKey, dirDefault));

    // 结果图扩展名跟随推理程序实际产出文件（out.png → png；out.jpg → jpg）
    std::string ext = "png";
    {
        const char* dot = std::strrchr(sourceImage.c_str(), '.');
        if (dot != nullptr && dot[1] != '\0')
        {
            ext = std::string(dot + 1);
        }
    }

    // inputImage = <rawDir>/<相机>/<小时>/<文件名>.jpg  或  <oldDir>/<子目录>/<文件名>.jpg
    // 结果图落到 <resultDir>/<相机或 old>/<子目录>/<文件名>.<ext>，与检测记录一一对应
    const std::string rel = logicalRelPath(inputImage, rawDir, oldDir);
    std::string target;
    if (!rel.empty())
    {
        // rel 形如 /front/xxx/y.jpg 或 /old/sub/y.jpg
        target = resultDir + replaceExt(rel, ext);
    }
    else
    {
        char name[64] = {0};
        ::snprintf(name, sizeof(name), "/misc/%d_%lld.%s",
                   (int)::getpid(), (long long)nowMs(), ext.c_str());
        target = resultDir + name;
    }

    const std::string dir = parentDir(target);
    if (!dir.empty())
    {
        Paths::makeDirs(dir);
    }

    // 拷贝（不用 rename：out.png 可能被下一次推理覆盖，且要跨文件系统）
    FILE* in = ::fopen(sourceImage.c_str(), "rb");
    if (in == nullptr)
    {
        LOG_ERROR("[AI] 打开结果图失败：%s", sourceImage.c_str());
        return std::string();
    }

    FILE* out = ::fopen(target.c_str(), "wb");
    if (out == nullptr)
    {
        ::fclose(in);
        LOG_ERROR("[AI] 创建结果图失败：%s", target.c_str());
        return std::string();
    }

    char buf[64 * 1024];
    size_t n = 0;
    while ((n = ::fread(buf, 1, sizeof(buf), in)) > 0)
    {
        if (::fwrite(buf, 1, n, out) != n)
        {
            break;
        }
    }

    ::fclose(in);
    ::fclose(out);
    return target;
}

} // namespace check
