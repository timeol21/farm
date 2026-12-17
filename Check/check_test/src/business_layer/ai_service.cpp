#include "business_layer/ai_service.h"

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <sstream>
#include <vector>

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

#include "common/config/config_manager.h"
#include "common/log/logger.h"
#include "common/stub_mode.h"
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

    const std::string workDir = Paths::resolve(aiCfg.getString("engine.work_dir", ""));
    const std::string exe     = aiCfg.getString("engine.executable", "./rknn_yolov5_demo");
    const std::string model   = aiCfg.getString("model.path", "./model/yolov5_fp.rknn");

    const std::string exePath   = workDir + "/" + (startsWith(exe, "./") ? exe.substr(2) : exe);
    const std::string modelPath = workDir + "/" + (startsWith(model, "./") ? model.substr(2) : model);

    if (!fileExists(exePath) || !fileExists(modelPath))
    {
        LOG_ERROR("[AI] 推理程序或模型缺失：exe=%s model=%s", exePath.c_str(), modelPath.c_str());
        return false;
    }

    ready_ = true;
    LOG_INFO("[AI] 推理通道就绪：%s", exePath.c_str());
    return true;
}

bool AiService::ready()
{
    return checkEngine();
}

AiService::DetectResult AiService::detect(const Frame& frame)
{
    DetectResult result;
    result.label  = "NONE";
    result.detail = "{}";

    /*
        全桩模式：不调 rknn_yolov5_demo，也不检查推理环境。
        按"每一步都完成好了"的约定返回：推理成功、0 个目标（即合格）。
        不合格分支不在这里注入——判定由 InspectionService 按 stub.ng_every 注入，
        这样"AI 成功"与"判定为 NG"两件事不会被混为一谈。
    */
    if (StubMode::enabled())
    {
        result.ok         = true;
        result.label      = "STUB";
        result.score      = 0.0f;
        result.count      = 0;
        result.detail     = "{\"stub\":true,\"inference\":\"skipped\",\"objects\":0}";
        result.resultText = writeResultText(frame.sourcePath, result, 0);

        static int stubLogged = 0;
        if (stubLogged < 3)
        {
            ++stubLogged;
            LOG_INFO("[AI] 桩模式：未执行推理，按合格返回（图像=%s）",
                     frame.sourcePath.empty() ? "-" : frame.sourcePath.c_str());
        }
        else
        {
            LOG_DEBUG("[AI] 桩模式：按合格返回（图像=%s）",
                      frame.sourcePath.empty() ? "-" : frame.sourcePath.c_str());
        }
        return result;
    }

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

    const std::string workDir = Paths::resolve(aiCfg.getString("engine.work_dir", ""));
    const std::string exe     = aiCfg.getString("engine.executable", "./rknn_yolov5_demo");
    const std::string model   = aiCfg.getString("model.path", "./model/yolov5_fp.rknn");
    const std::string ldPath  = aiCfg.getString("engine.ld_library_path", "./lib");
    const int         timeout = aiCfg.getInt("engine.timeout_ms", 8000);

    // 先删掉上一轮的结果图，避免把旧图当本轮结果
    const std::string outPng = workDir + "/out.png";
    ::unlink(outPng.c_str());

    std::string command;
    command  = "cd '";
    command += workDir;
    command += "' && LD_LIBRARY_PATH='";
    command += ldPath;
    command += "' '";
    command += exe;
    command += "' '";
    command += model;
    command += "' '";
    command += inputPath;
    command += "' 2>&1";

    const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
    std::string output;
    int exitCode = 0;
    {
        std::lock_guard<std::mutex> lock(g_inferMutex);
        exitCode = runShell(command, output, timeout);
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
            nlohmann::json box;
            box["label"] = label;
            box["score"] = conf;
            box["x1"]    = x1;
            box["y1"]    = y1;
            box["x2"]    = x2;
            box["y2"]    = y2;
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
    result.label = topLabel;
    result.score = topScore;

    // ---- 结果图归档：photo/result/<相机>/<小时>/<同名>.png ----
    result.resultImage = archiveResultImage(outPng, frame.sourcePath);

    nlohmann::json detail;
    detail["count"]        = result.count;
    detail["top_label"]    = topLabel;
    detail["top_score"]    = topScore;
    detail["cost_ms"]      = costMs;
    detail["result_image"] = result.resultImage;
    detail["boxes"]        = boxes;
    result.detail = detail.dump();

    // ---- 结果文本（暂存，将来入数据库时替换这里）----
    if (aiCfg.getBool("io.write_result_txt", true))
    {
        const std::string source = frame.sourcePath.empty() ? inputPath : frame.sourcePath;
        result.resultText = writeResultText(source, result, costMs);
    }

    LOG_INFO("[AI] 识别完成：%d 个目标 最高=%s(%.2f) 用时=%lldms 结果图=%s",
             result.count, topLabel.c_str(), topScore, costMs,
             result.resultImage.empty() ? "-" : result.resultImage.c_str());
    return result;
}

std::string AiService::writeResultText(const std::string& inputImage,
                                       const DetectResult& result,
                                       long long costMs) const
{
    const Config& aiCfg = ConfigManager::instance().ai();

    const std::string rawDir = Paths::resolve(aiCfg.getString("io.raw_dir", "photo/raw"));
    const std::string txtDir = Paths::resolve(aiCfg.getString("io.result_txt_dir",
                                                             "photo/result_txt"));

    // 与原图同结构：<txtDir>/<相机>/<小时>/<同名>.txt
    std::string target;
    if (!inputImage.empty() && startsWith(inputImage, rawDir + "/"))
    {
        const std::string rel = inputImage.substr(rawDir.size());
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
    ::fprintf(fp, "%s [INFO ] 检出: %d 个目标 最高=%s(%.3f) 用时=%lldms\n",
              stamp.c_str(), result.count, result.label.c_str(), result.score, costMs);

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
                ::fprintf(fp, "%s [INFO ] 目标%d: %s @ (%d,%d)-(%d,%d) score=%.3f\n",
                          stamp.c_str(), index,
                          (*it).value("label", std::string("?")).c_str(),
                          (*it).value("x1", 0), (*it).value("y1", 0),
                          (*it).value("x2", 0), (*it).value("y2", 0),
                          (*it).value("score", 0.0f));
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

std::string AiService::archiveResultImage(const std::string& sourcePng,
                                          const std::string& inputImage) const
{
    if (sourcePng.empty() || !fileExists(sourcePng))
    {
        LOG_WARN("[AI] 未找到结果图 %s（推理程序未产出 out.png）", sourcePng.c_str());
        return std::string();
    }

    const Config& aiCfg    = ConfigManager::instance().ai();
    const std::string rawDir    = Paths::resolve(aiCfg.getString("io.raw_dir", "photo/raw"));
    const std::string resultDir = Paths::resolve(aiCfg.getString("io.result_dir", "photo/result"));

    // inputImage = <rawDir>/<相机>/<小时>/<文件名>.jpg
    // 结果图落到 <resultDir>/<相机>/<小时>/<文件名>.png，与检测记录一一对应
    std::string target;
    if (!inputImage.empty() && startsWith(inputImage, rawDir + "/"))
    {
        const std::string rel = inputImage.substr(rawDir.size());   // /front/xxx/y.jpg
        target = resultDir + replaceExt(rel, "png");
    }
    else
    {
        char name[64] = {0};
        ::snprintf(name, sizeof(name), "/misc/%d_%lld.png",
                   (int)::getpid(), (long long)nowMs());
        target = resultDir + name;
    }

    const std::string dir = parentDir(target);
    if (!dir.empty())
    {
        Paths::makeDirs(dir);
    }

    // 拷贝（不用 rename：out.png 可能被下一次推理覆盖，且要跨文件系统）
    FILE* in = ::fopen(sourcePng.c_str(), "rb");
    if (in == nullptr)
    {
        LOG_ERROR("[AI] 打开结果图失败：%s", sourcePng.c_str());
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
