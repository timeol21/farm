#ifndef CHECK_COMMON_OPTIONS_H
#define CHECK_COMMON_OPTIONS_H

#include <cstring>
#include <string>

namespace check
{

/*
    启动参数（基础设施）
    职责：把命令行参数收敛为一个纯数据结构，供各层按需读取。
    约束：不承载业务含义，不访问任何其它模块。

    --root        项目根目录；缺省由可执行文件位置自动推导（/proc/self/exe）
    --config-dir  配置目录；相对路径按项目根解析，缺省 <root>/config
    --log-dir     日志目录；相对路径按项目根解析，缺省取配置项 log.dir
    --selftest    跑一遍全链路自检后退出
    --inspect     现场验证：真实跑一次检测流程（真拍照、真推理、真落盘）后退出
    --flow-test   无硬件联调：用仿真产线代替 PLC 探头与电机，跑完整条自动流程后退出
    --stub        全桩模式：无相机、无 PLC、无传感器、无电机驱动，整条链路照常跑
                  （叶子实现只返回成功；探头信号由虚拟产线给出；AI 不推理直接按合格返回）
    --preflight   只读预检：检查环境后立即退出，不启动任何线程、不做推理
    --resume      忽略 third_party/runtime/PAUSED 标记强行启动（人工确认故障已排除后才用）
*/
struct Options
{
    bool        selfTest  = false;
    bool        inspect   = false;
    bool        flowTest  = false;
    bool        stub      = false;
    bool        preflight = false;
    bool        resume    = false;
    std::string rootDir;                // 空 = 自动推导
    std::string configDir;              // 空 = <root>/config
    std::string logDir;                 // 空 = 取配置项

    static Options parse(int argc, char** argv)
    {
        Options options;

        for (int i = 1; i < argc; ++i)
        {
            if (::strcmp(argv[i], "--selftest") == 0)
            {
                options.selfTest = true;
            }
            else if (::strcmp(argv[i], "--inspect") == 0)
            {
                options.inspect = true;
            }
            else if (::strcmp(argv[i], "--flow-test") == 0)
            {
                options.flowTest = true;
            }
            else if (::strcmp(argv[i], "--stub") == 0)
            {
                options.stub = true;
            }
            else if (::strcmp(argv[i], "--preflight") == 0)
            {
                options.preflight = true;
            }
            else if (::strcmp(argv[i], "--resume") == 0)
            {
                options.resume = true;
            }
            else if (::strcmp(argv[i], "--root") == 0 && (i + 1) < argc)
            {
                options.rootDir = argv[++i];
            }
            else if (::strcmp(argv[i], "--config-dir") == 0 && (i + 1) < argc)
            {
                options.configDir = argv[++i];
            }
            else if (::strcmp(argv[i], "--log-dir") == 0 && (i + 1) < argc)
            {
                options.logDir = argv[++i];
            }
        }

        return options;
    }
};

} // namespace check

#endif // CHECK_COMMON_OPTIONS_H
