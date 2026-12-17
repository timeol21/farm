#ifndef RKNN_YOLOV5_LABEL_POLICY_H
#define RKNN_YOLOV5_LABEL_POLICY_H

/*
    标签策略：决定"哪个类算缺陷、哪个类算正常"

    背景：
        换用新模型后，客户图（out_defect.png）上统一写"有缺陷"，
        但模型输出的 11 个类里既有真缺陷（jiaohuance 等），也有正常结构（luomaoce 等）。
        一律画红框"有缺陷"，正常件也会被标成缺陷。
        因此把"哪个类算缺陷"外置成 JSON，现场改、不用重编译。

    文件格式（刻意用扁平结构，便于下面的极简解析器读取，不引入 JSON 三方库）：
        {
            "defect_labels": ["jiaohuance", "luowen"],
            "ok_labels":     ["luomaoce", "jiaozuoxia"],
            "unknown":       "skip",
            "min_confidence_defect": 0.0,
            "min_confidence_result": 0.0
        }

    三档动作：
        Defect  -> 客户图画红框 + "有缺陷"
        Ok      -> 客户图什么都不画（无框、无类别名、无置信度）
        Unknown -> 两个名单都没匹配到（多半是标签名拼错，或模型升级新增了类）
                   按 "unknown" 字段兜底：skip=不画并告警（默认），defect=仍按缺陷画

    两条硬约束：
        1. 本策略只影响"画图"。stdout 的检出行永远全量打印，
           业务层靠它统计 count / top_label / 写 result_txt，不能被过滤掉。
        2. 调试图 out.png 不受 defect/ok 名单影响，始终全量画，
           这样模型误检、漏配在图上还能看到。
*/

#include <cstdlib>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace label_policy
{

enum class Action
{
    Defect,
    Ok,
    Unknown
};

namespace detail
{

inline std::string readWholeFile(const char* path)
{
    if (path == nullptr || path[0] == '\0')
    {
        return std::string();
    }

    std::ifstream ifs(path, std::ios::in | std::ios::binary);
    if (!ifs.is_open())
    {
        return std::string();
    }

    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

// 取 "key": [ "...", "..." ] 里的全部字符串
inline std::vector<std::string> stringArray(const std::string& text, const std::string& key)
{
    std::vector<std::string> out;

    const std::string token = "\"" + key + "\"";
    size_t pos = text.find(token);
    if (pos == std::string::npos)
    {
        return out;
    }

    pos = text.find('[', pos + token.size());
    if (pos == std::string::npos)
    {
        return out;
    }

    bool        inString = false;
    std::string current;

    for (size_t i = pos + 1; i < text.size(); ++i)
    {
        const char c = text[i];
        if (inString)
        {
            if (c == '"')
            {
                out.push_back(current);
                current.clear();
                inString = false;
            }
            else
            {
                current.push_back(c);
            }
        }
        else
        {
            if (c == '"')
            {
                inString = true;
            }
            else if (c == ']')
            {
                break;
            }
        }
    }

    return out;
}

// 取 "key": "value" 里的字符串
inline std::string stringValue(const std::string& text, const std::string& key,
                               const std::string& fallback)
{
    const std::string token = "\"" + key + "\"";
    size_t pos = text.find(token);
    if (pos == std::string::npos)
    {
        return fallback;
    }

    pos = text.find('"', pos + token.size());
    if (pos == std::string::npos)
    {
        return fallback;
    }

    const size_t end = text.find('"', pos + 1);
    if (end == std::string::npos)
    {
        return fallback;
    }

    return text.substr(pos + 1, end - pos - 1);
}

// 取 "key": 12.34 里的浮点数
inline float floatValue(const std::string& text, const std::string& key, float fallback)
{
    const std::string token = "\"" + key + "\"";
    size_t pos = text.find(token);
    if (pos == std::string::npos)
    {
        return fallback;
    }

    pos = text.find(':', pos + token.size());
    if (pos == std::string::npos)
    {
        return fallback;
    }

    const char* begin = text.c_str() + pos + 1;
    char*       end   = nullptr;
    const double v    = ::strtod(begin, &end);
    if (end == begin)
    {
        return fallback;
    }

    return (float)v;
}

} // namespace detail

class Policy
{
public:
    // 读不到文件返回 false；此时 main 会退化为"全部标有缺陷"（与改造前一致）
    bool load(const char* path)
    {
        const std::string text = detail::readWholeFile(path);
        if (text.empty())
        {
            loaded_ = false;
            return false;
        }

        for (const std::string& s : detail::stringArray(text, "defect_labels"))
        {
            defect_.insert(s);
        }
        for (const std::string& s : detail::stringArray(text, "ok_labels"))
        {
            ok_.insert(s);
        }

        const std::string unknown = detail::stringValue(text, "unknown", "skip");
        unknownAsDefect_          = (unknown == "defect");

        minConfDefect_ = detail::floatValue(text, "min_confidence_defect", 0.0f);
        minConfResult_ = detail::floatValue(text, "min_confidence_result", 0.0f);

        loaded_ = true;
        return true;
    }

    bool   loaded() const { return loaded_; }
    size_t defectCount() const { return defect_.size(); }
    size_t okCount() const { return ok_.size(); }
    float  minConfDefect() const { return minConfDefect_; }
    float  minConfResult() const { return minConfResult_; }
    bool   unknownAsDefect() const { return unknownAsDefect_; }

    Action actionOf(const char* label) const
    {
        if (label == nullptr || label[0] == '\0')
        {
            return Action::Unknown;
        }

        const std::string key(label);

        if (defect_.count(key) != 0)
        {
            return Action::Defect;
        }
        if (ok_.count(key) != 0)
        {
            return Action::Ok;
        }

        return Action::Unknown;
    }

private:
    std::set<std::string> defect_;
    std::set<std::string> ok_;
    bool                  loaded_          = false;
    bool                  unknownAsDefect_ = false;
    float                 minConfDefect_   = 0.0f;
    float                 minConfResult_   = 0.0f;
};

} // namespace label_policy

#endif // RKNN_YOLOV5_LABEL_POLICY_H
