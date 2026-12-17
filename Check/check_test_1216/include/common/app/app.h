#ifndef CHECK_COMMON_APP_H
#define CHECK_COMMON_APP_H

#include "common/config/options.h"

namespace check
{

/*
    进程生命周期（基础设施）
    职责：收敛进程级的公共动作——参数解析、配置加载、日志初始化、
          运行保护安装、退出信号等待、收尾关闭。
    约束：不认识任何业务层/表现层/数据层类型；
          各层只允许调用 init / waitForExit / shutdown，不得反向依赖。
*/
class App
{
public:
    // 参数 → 配置 → 日志 → 保护机制，四者必须最先就绪
    // 返回 false 表示前置条件不满足，调用方应立即退出
    static bool init(int argc, char** argv);

    // 启动参数（只读）
    static const Options& options();

    // 阻塞至收到 SIGINT / SIGTERM，或保护机制触发暂停
    static void waitForExit();

    // 收尾：停止保护机制、关闭日志
    static void shutdown();

    /*
        只读预检（--preflight）
        全部为读操作（仅写临时文件验证可写性并立即删除），不启动任何线程、
        不加载推理引擎、不碰设备。返回：
          0  环境满足运行条件
          2  存在禁止运行项（如 NPU 库与驱动版本不一致、磁盘不足）
          1  预检自身无法进行（如项目根定位失败）
    */
    static int preflight(int argc, char** argv);

    /*
        登记推理库基线（--record-rknn-lib）
        把当前 engine.work_dir 下 demo 自带的 librknnrt.so 指纹写入
        third_party/runtime/rknnrt_baseline.md5，供 --preflight 做一致性校验。
        换模型 / 换 RKNN 运行库后执行一次即可。返回 0 成功，1 失败。
    */
    static int recordRknnLib(int argc, char** argv);

private:
    App() = delete;
};

} // namespace check

#endif // CHECK_COMMON_APP_H
