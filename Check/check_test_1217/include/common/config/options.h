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
    --preflight   只读预检：检查环境后立即退出，不启动任何线程、不做推理
    --resume      忽略 third_party/runtime/PAUSED 标记强行启动（人工确认故障已排除后才用）
    --capture     单次拍照识别：拍一张 → 跑一次 AI → 结果落盘后退出（无业务流程）
    --infer 批量识别：把 photo/raw/<机位>/ 下的所有图片逐张跑 AI（不用相机），
                  结果按 <结果目录>/<机位>/<原相对路径> 落盘后退出
    --position <机位> 可选，仅配合 --infer：只扫描 photo/raw/<机位>/ 指定机位目录，
                  不移动/不读取其他机位图片，输出仍镜像到 <结果目录>/<机位>/...
    --record-rknn-lib 把当前推理程序自带的 librknnrt.so 指纹登记为项目基线，
                  写 third_party/runtime/rknnrt_baseline.md5 后退出（换模型/换库时用一次）
*/
struct Options
{
    bool        selfTest   = false;
    bool        preflight  = false;
    bool        resume     = false;
    bool        capture    = false;
    bool        inferBatch = false;
    bool        recordRknnLib = false;
    std::string rootDir;                // 空 = 自动推导
    std::string configDir;              // 空 = <root>/config
    std::string logDir;                 // 空 = 取配置项
    std::string positionFilter;         // --position <机位>；空 = 全部机位

    static Options parse(int argc, char** argv)
    {
        Options options;

        for (int i = 1; i < argc; ++i)
        {
            if (::strcmp(argv[i], "--selftest") == 0)
            {
                options.selfTest = true;
            }
            else if (::strcmp(argv[i], "--preflight") == 0)
            {
                options.preflight = true;
            }
            else if (::strcmp(argv[i], "--resume") == 0)
            {
                options.resume = true;
            }
            else if (::strcmp(argv[i], "--capture") == 0)
            {
                options.capture = true;
            }
            else if (::strcmp(argv[i], "--infer") == 0)
            {
                options.inferBatch = true;
            }
            else if (::strcmp(argv[i], "--record-rknn-lib") == 0)
            {
                options.recordRknnLib = true;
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
            else if (::strcmp(argv[i], "--position") == 0 && (i + 1) < argc)
            {
                options.positionFilter = argv[++i];
            }
        }

        return options;
    }
};

} // namespace check

#endif // CHECK_COMMON_OPTIONS_H
