#include "common/app/app.h"

#include <errno.h>
#include <csignal>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include <chrono>
#include <string>
#include <thread>

#include "common/config/config_manager.h"
#include "common/guard/guard.h"
#include "common/log/logger.h"
#include "common/paths/paths.h"

namespace check
{
namespace
{

Options               g_options;
volatile sig_atomic_t g_quit = 0;

void onExitSignal(int)
{
    g_quit = 1;
}

bool fileExists(const std::string& path)
{
    struct stat st;
    return ::stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

// 从 path 逐级向上找到第一个真实存在的目录，判断其是否可写
bool nearestWritable(const std::string& path)
{
    std::string cur = path;
    for (int i = 0; i < 8 && !cur.empty(); ++i)
    {
        struct stat st;
        if (::stat(cur.c_str(), &st) == 0)
        {
            if (!S_ISDIR(st.st_mode))
            {
                return false;
            }
            return ::access(cur.c_str(), W_OK | X_OK) == 0;
        }
        const std::string::size_type pos = cur.find_last_of('/');
        if (pos == std::string::npos)
        {
            break;
        }
        cur = (pos == 0) ? "/" : cur.substr(0, pos);
    }
    return false;
}

// 真实写一次再删除，确认目录可写（预检唯一的写操作）
bool writeProbe(const std::string& dir)
{
    struct stat st;
    if (::stat(dir.c_str(), &st) != 0)
    {
        return nearestWritable(dir);
    }
    const std::string probe = dir + "/.preflight_probe";
    FILE* fp = ::fopen(probe.c_str(), "w");
    if (fp == nullptr)
    {
        return false;
    }
    ::fputs("ok", fp);
    ::fclose(fp);
    const bool ok = ::unlink(probe.c_str()) == 0;
    return ok;
}

std::string md5Of(const std::string& path)
{
    if (!fileExists(path))
    {
        return std::string();
    }
    char cmd[600];
    ::snprintf(cmd, sizeof(cmd), "md5sum '%s' 2>/dev/null", path.c_str());
    FILE* fp = ::popen(cmd, "r");
    if (fp == nullptr)
    {
        return std::string();
    }
    char buf[128];
    std::string out;
    if (::fgets(buf, sizeof(buf), fp) != nullptr)
    {
        out.assign(buf);
    }
    ::pclose(fp);
    const std::string::size_type sp = out.find(' ');
    return sp == std::string::npos ? std::string() : out.substr(0, sp);
}

struct PreflightReport
{
    int         fails  = 0;
    int         warns  = 0;

    void ok(const char* fmt, const char* a = "", const char* b = "")
    {
        ::printf("[ OK ] ");
        ::printf(fmt, a, b);
        ::printf("\n");
    }

    void warn(const char* fmt, const char* a = "", const char* b = "")
    {
        ::printf("[WARN] ");
        ::printf(fmt, a, b);
        ::printf("\n");
        ++warns;
    }

    void fail(const char* fmt, const char* a = "", const char* b = "")
    {
        ::printf("[FAIL] ");
        ::printf(fmt, a, b);
        ::printf("\n");
        ++fails;
    }
};

/*
    推理库基线文件：third_party/runtime/rknnrt_baseline.md5
    首行第一个字段是 md5；第二行是登记时间与来源路径（仅便于追溯，不参与比较）。
    放在工程内部而不是指向别的项目：整个项目搬到任何路径都能自证一致。
*/
std::string baselineFilePath()
{
    return Paths::resolve("third_party/runtime/rknnrt_baseline.md5");
}

std::string readBaselineMd5()
{
    FILE* fp = ::fopen(baselineFilePath().c_str(), "r");
    if (fp == nullptr)
    {
        return std::string();
    }

    char        buf[512] = {0};
    std::string md5;
    if (::fgets(buf, sizeof(buf), fp) != nullptr)
    {
        std::string line(buf);
        ::fclose(fp);

        const std::string::size_type sp = line.find_first_of(" \t\r\n");
        md5 = (sp == std::string::npos) ? line : line.substr(0, sp);
    }
    else
    {
        ::fclose(fp);
    }

    // 极短的必然是残缺文件，按"没有基线"处理
    return (md5.size() == 32) ? md5 : std::string();
}

} // namespace

bool App::init(int argc, char** argv)
{
    g_options = Options::parse(argc, argv);

    // 1) 项目根目录：优先 --root，否则由 /proc/self/exe 推导
    if (!Paths::init(g_options.rootDir))
    {
        ::fprintf(stderr, "[FATAL] 无法确定项目根目录，请用 --root <dir> 指定\n");
        return false;
    }

    // 2) 日志：先用默认参数打开，保证配置加载失败也能留下记录
    Logger& logger = Logger::instance();
    logger.init("info", Paths::resolve(g_options.logDir.empty() ? "log" : g_options.logDir));

    // 3) 崩溃兜底：早于一切业务代码安装，保证之后任何异常都有记录
    Guard::installSignalHandlers();

    // 4) 上次异常收尾留下的暂停标记：未获人工确认前拒绝运行
    if (!g_options.resume && Guard::hasPauseMarker())
    {
        const std::string marker = Guard::pauseMarkerReason();
        LOG_ERROR("检测到暂停标记 %s/PAUSED，拒绝启动。", Guard::runtimeDir().c_str());
        LOG_ERROR("上次运行未正常收尾，记录如下：\n%s", marker.c_str());
        LOG_ERROR("确认故障已排除后，使用 --resume 启动（或删除 third_party/runtime/PAUSED）");
        return false;
    }

    // 5) 配置目录：相对路径按项目根解析
    const std::string configDir =
        Paths::resolve(g_options.configDir.empty() ? "config" : g_options.configDir);

    ConfigManager& configs = ConfigManager::instance();
    if (!configs.load(configDir))
    {
        LOG_ERROR("配置加载失败，进程退出。配置目录: %s", configDir.c_str());
        return false;
    }

    // 6) 按配置重设日志级别与目录
    const Config& system = configs.system();
    const std::string level = system.getString("log.level", "info");
    const std::string logDir =
        Paths::resolve(g_options.logDir.empty() ? system.getString("log.dir", "log")
                                                : g_options.logDir);

    logger.shutdown();
    logger.init(level, logDir);

    LOG_INFO("============================================================");
    LOG_INFO("  %s  启动", system.getString("box.name", "check_test").c_str());
    LOG_INFO("  盒子编号: %s", system.getString("box.id", "-").c_str());
    LOG_INFO("  项目根目录: %s", Paths::root().c_str());
    LOG_INFO("  配置目录: %s", configDir.c_str());
    LOG_INFO("  日志目录: %s", logDir.c_str());
    LOG_INFO("  资源状态: %s", Guard::snapshot(system).c_str());
    LOG_INFO("============================================================");

    // 7) 资源守护线程：越限自动暂停，不自动重启
    Guard::instance().start(system);

    return true;
}

const Options& App::options()
{
    return g_options;
}

void App::waitForExit()
{
    ::signal(SIGINT, onExitSignal);
    ::signal(SIGTERM, onExitSignal);

    LOG_INFO("运行中，Ctrl+C 退出（资源越限或异常会由保护机制自动暂停）");

    while (g_quit == 0 && !Guard::instance().paused())
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }

    if (Guard::instance().paused())
    {
        LOG_ERROR("保护机制触发暂停：%s", Guard::instance().pauseReason().c_str());
    }
    else
    {
        LOG_INFO("收到退出信号，开始停止服务");
    }
}

void App::shutdown()
{
    Guard::instance().stop();
    Logger::instance().shutdown();
}

int App::recordRknnLib(int argc, char** argv)
{
    const Options options = Options::parse(argc, argv);

    if (!Paths::init(options.rootDir))
    {
        ::printf("[FAIL] 无法确定项目根目录\n");
        return 1;
    }

    const std::string configDir =
        Paths::resolve(options.configDir.empty() ? "config" : options.configDir);
    if (!ConfigManager::instance().load(configDir))
    {
        ::printf("[FAIL] 配置解析失败: %s\n", configDir.c_str());
        return 1;
    }

    const Config& ai = ConfigManager::instance().ai();
    const std::string workDir = Paths::resolve(ai.getString("engine.work_dir", ""));
    const std::string demoLib = workDir + "/lib/librknnrt.so";

    ::printf("================ 登记推理库基线 ================\n");
    ::printf("推理程序目录: %s\n", workDir.c_str());
    ::printf("运行库:       %s\n", demoLib.c_str());

    const std::string md5 = md5Of(demoLib);
    if (md5.empty())
    {
        ::printf("[FAIL] 读不到运行库（文件不存在或 md5sum 不可用）\n");
        return 1;
    }

    const std::string target = baselineFilePath();
    const std::string dir    = target.substr(0, target.find_last_of('/'));
    if (!dir.empty() && !Paths::makeDirs(dir))
    {
        ::printf("[FAIL] 建目录失败: %s\n", dir.c_str());
        return 1;
    }

    FILE* fp = ::fopen(target.c_str(), "w");
    if (fp == nullptr)
    {
        ::printf("[FAIL] 写基线文件失败: %s\n", target.c_str());
        return 1;
    }
    ::fprintf(fp, "%s\n", md5.c_str());
    ::fprintf(fp, "recorded-by=--record-rknn-lib source=%s\n", demoLib.c_str());
    ::fclose(fp);

    ::printf("[ OK ] 已登记 md5=%s\n", md5.c_str());
    ::printf("       文件: %s\n", target.c_str());
    ::printf("       之后 --preflight 会拿这个指纹校验推理库；再次换库后重跑本命令即可\n");
    return 0;
}

int App::preflight(int argc, char** argv)
{
    const Options options = Options::parse(argc, argv);
    PreflightReport report;

    ::printf("================ check_test 只读预检 ================\n");

    // 1) 项目根
    if (!Paths::init(options.rootDir))
    {
        report.fail("无法确定项目根目录（/proc/self/exe 读取失败）");
        ::printf("结论: 禁止运行\n");
        return 1;
    }
    report.ok("项目根目录: %s", Paths::root().c_str());
    ::printf("       当前可执行文件解析出的根目录不依赖 cwd，可整体搬迁\n");

    // 2) 四份配置
    const std::string configDir =
        Paths::resolve(options.configDir.empty() ? "config" : options.configDir);
    const char* names[] = {"system.json", "devices.json", "protocols.json", "ai.json"};
    bool allConfigOk = true;
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
    {
        const std::string p = configDir + "/" + names[i];
        if (!fileExists(p))
        {
            report.fail("配置缺失: %s", p.c_str());
            allConfigOk = false;
        }
    }
    if (allConfigOk)
    {
        report.ok("四份配置均存在: %s", configDir.c_str());
    }

    ConfigManager& configs = ConfigManager::instance();
    if (!configs.load(configDir))
    {
        report.fail("配置解析失败（JSON 语法或必填段缺失），详见上方日志");
        ::printf("结论: 禁止运行\n");
        return 2;
    }
    report.ok("配置解析通过");

    const Config& system = configs.system();
    const Config& ai     = configs.ai();

    // 3) 存储目录可写
    const char* photoDirs[] = {"photo/raw", "photo/result", "photo/result_defect",
                               "photo/archive"};
    for (size_t i = 0; i < sizeof(photoDirs) / sizeof(photoDirs[0]); ++i)
    {
        const std::string abs = Paths::resolve(photoDirs[i]);
        if (writeProbe(abs))
        {
            report.ok("目录可写: %s", abs.c_str());
        }
        else
        {
            report.fail("目录不可写: %s", abs.c_str());
        }
    }

    // 4) 资源余量（复用保护机制的判定，确保预检与运行期口径一致）
    const std::string resReason = Guard::evaluate(system);
    ::printf("[INFO] %s\n", Guard::snapshot(system).c_str());
    if (resReason.empty())
    {
        report.ok("资源余量正常");
    }
    else if (resReason.find("磁盘") != std::string::npos)
    {
        report.fail("磁盘不足，继续运行会写满分区: %s", resReason.c_str());
    }
    else
    {
        report.warn("资源偏紧（运行期会触发暂停）: %s", resReason.c_str());
    }

    // 5) 上次的暂停标记
    if (Guard::hasPauseMarker())
    {
        const std::string reason = Guard::pauseMarkerReason();
        report.warn("存在暂停标记 third_party/runtime/PAUSED，需人工确认后 --resume");
        ::printf("       %s\n", reason.c_str());
    }
    else
    {
        report.ok("无暂停标记");
    }

    // 6) NPU 推理链路（只在板端有意义，x86 上仅提示）
    //
    //    判据说明（2026-11-28 改）：
    //      板端实际加载的是演示程序目录下的 librknnrt.so（RUNPATH=$ORIGIN/lib），
    //      系统 /usr/lib 那份根本不会被加载，因此"与系统库不一致"只作提示。
    //      真正要看的是"与项目自己登记过的可用组合是否一致"——
    //      基线存在 third_party/runtime/rknnrt_baseline.md5，跟着工程一起走，
    //      不再依赖 ../check_main 这种工程外路径（换目录/换机器就失效）。
    const std::string workDir = Paths::resolve(ai.getString("engine.work_dir", ""));
    const std::string demoLib = workDir + "/lib/librknnrt.so";
    const std::string sysLib  = "/usr/lib/librknnrt.so";

    if (workDir.empty() || !writeProbe(workDir))
    {
        report.warn("推理工作目录不可用: %s", workDir.c_str());
    }
    else
    {
        report.ok("推理工作目录可写: %s", workDir.c_str());
    }

    if (::access("/dev/rknpu", F_OK) == 0)
    {
        report.ok("NPU 设备节点存在: /dev/rknpu");
    }
    else if (::access("/dev/dri", F_OK) == 0)
    {
        report.ok("图形/NPU 设备节点存在: /dev/dri");
    }
    else
    {
        report.warn("无 NPU 设备节点（本机非板端环境属正常）");
    }

    const std::string md5Demo = md5Of(demoLib);
    const std::string md5Sys  = md5Of(sysLib);
    const std::string md5Base = readBaselineMd5();

    if (!md5Demo.empty())
    {
        report.ok("演示程序实际加载的库: %s", demoLib.c_str());
    }
    else
    {
        report.warn("演示程序自带 librknnrt.so 不存在: %s", demoLib.c_str());
    }

    // 关键判据：与项目自己登记过的推理库指纹是否一致
    if (!md5Base.empty() && !md5Demo.empty())
    {
        if (md5Base == md5Demo)
        {
            report.ok("推理库与项目登记基线一致（%s）", md5Base.c_str());
        }
        else
        {
            const bool aiEnabled = ai.getBool("engine.enabled", false);
            if (aiEnabled)
            {
                report.fail("推理库与登记基线不一致：base=%s demo=%s；确认无误后执行 "
                            "./build/check_test --record-rknn-lib 重新登记",
                            md5Base.c_str(), md5Demo.c_str());
            }
            else
            {
                report.warn("推理库与登记基线不一致（推理已关闭）：base=%s demo=%s",
                            md5Base.c_str(), md5Demo.c_str());
            }
        }
    }
    else if (md5Base.empty())
    {
        report.warn("未登记推理库基线（%s）；执行 ./build/check_test --record-rknn-lib 登记后可启用一致性校验",
                    baselineFilePath().c_str());
    }

    // 系统库差异仅作提示：演示程序 RUNPATH=$ORIGIN/lib，不会加载系统库
    if (!md5Sys.empty() && !md5Demo.empty() && md5Sys != md5Demo)
    {
        report.ok("系统库与演示库不同（正常，演示程序按 RUNPATH 用自己那份）");
    }

    // 驱动版本（需要 root；读不到只提示）
    char drv[128] = {0};
    FILE* fp = ::fopen("/sys/kernel/debug/rknpu/version", "r");
    if (fp != nullptr)
    {
        if (::fgets(drv, sizeof(drv), fp) == nullptr)
        {
            drv[0] = '\0';
        }
        ::fclose(fp);
    }
    if (drv[0] != '\0')
    {
        report.ok("NPU 驱动版本: %s", drv);
    }
    else
    {
        report.warn("读不到 NPU 驱动版本（/sys/kernel/debug/rknpu/version 需 root）");
    }

    ::printf("----------------------------------------------------\n");
    ::printf("结论: %s（FAIL=%d, WARN=%d）\n",
             report.fails == 0 ? "可以运行" : "禁止运行", report.fails, report.warns);
    ::printf("====================================================\n");

    return report.fails == 0 ? 0 : 2;
}

} // namespace check
