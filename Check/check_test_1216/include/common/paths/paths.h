#ifndef CHECK_COMMON_PATHS_H
#define CHECK_COMMON_PATHS_H

#include <ctime>
#include <string>
#include <vector>

namespace check
{

/*
    基础设施 · 路径解析
    职责：
      1) 推导项目根目录（可执行文件位置 → 上溯，不依赖 cwd）
      2) 把配置里的相对路径统一解析为绝对路径（相对项目根，不相对 cwd）
      3) 提供按小时分区的图片目录，并按保留时长清理过期分区
    约束：
      - 只做路径字符串处理与目录创建/清理，不承载业务语义
      - 不依赖任何层，任何层都可调用
    可移植性：
      项目整体搬到任意路径后，只要保持内部相对结构，无需改任何配置。
*/
class Paths
{
public:
    // rootOverride 为空时，由 /proc/self/exe 自动推导；返回 false 表示推导失败
    static bool init(const std::string& rootOverride = "");

    static const std::string& root();
    static bool               ready();

    // 相对路径 → 绝对路径；已是绝对路径则原样返回
    static std::string resolve(const std::string& path);

    // 递归创建目录（等价 mkdir -p）
    static bool makeDirs(const std::string& absPath);

    // 小时分区目录名：YYYYMMDD_HH（t 为 0 时取当前时间）
    static std::string hourStamp(std::time_t t = 0);

    // <root>/<relBase>/<camera>/<YYYYMMDD_HH>
    static std::string hourlyDir(const std::string& relBase,
                                 const std::string& camera,
                                 std::time_t       t = 0);

    // 创建某个相机的当前小时目录，返回绝对路径；失败返回空串
    static std::string ensureHourlyDir(const std::string& relBase,
                                       const std::string& camera,
                                       std::time_t       t = 0);

    /*
        清理过期分区：扫描 <root>/<relBase>/<camera>/ 下的子目录，
        名称严格匹配 YYYYMMDD_HH 的才处理，删除早于 retentionHours 的整个目录。
        返回删除的目录数量；-1 表示目录不可读。
        安全约束：只删除该层下形如 8位数字_2位数字 的目录，其余一概不动。
    */
    static int purgeExpired(const std::string& relBase,
                            int                retentionHours,
                            const std::vector<std::string>& cameras);

    // 从 "YYYYMMDD_HH" 解析出 time_t；格式不符返回 0
    static std::time_t parseHourStamp(const std::string& name);

    // 列出某相机目录下的小时分区（升序）
    static std::vector<std::string> listHourlyDirs(const std::string& relBase,
                                                   const std::string& camera);

    // 在目录中找第一个指定后缀的文件（不递归），返回绝对路径；无则返回空串
    static std::string firstFileWithExt(const std::string& absDir,
                                        const std::vector<std::string>& exts);

    // 取文件名主干与扩展名
    static std::string stem(const std::string& filename);
    static std::string ext(const std::string& filename);

private:
    Paths() = delete;
};

} // namespace check

#endif // CHECK_COMMON_PATHS_H
