#ifndef RKNN_YOLOV5_LABEL_POLICY_H
#define RKNN_YOLOV5_LABEL_POLICY_H

/*
    标签策略（含按机位的区域 ROI 规则）：决定"哪个类算缺陷、哪个类算正常"

    策略 JSON 由主程序 ai_service.cpp 按当前机位合成后写入临时文件，
    作为 argv[3] 传给本 demo。demo 不再自己解析全局 positions，只认扁平字段：

        {
            "defect_labels": ["noluowen", ...],
            "ok_labels":     ["luowen", ...],
            "unknown":       "skip",                // skip(默认) | defect
            "min_confidence_defect": 0.0,
            "min_confidence_result": 0.0,
            "label_texts": { "noluowen": "螺纹缺陷" },  // 可选：机位级默认中文标注（标签 -> 中文）
            "regions": [                            // 可选，按顺序匹配
                {
                    "name": "下半区域",
                    "rect": [0, 50, 100, 100],      // [x1,y1,x2,y2]，原图宽高百分比 0~100
                    "defect_labels": ["luowen"],
                    "ok_labels": [],
                    "label_texts": { "luowen": "胶圈缺陷" } // 可选：区域内标签专属中文标注
                }
            ]
        }

    判定口径（actionOf / decide）：
        1) 取检测框中心点 (cx, cy)，换算成原图宽高百分比；
        2) 按 regions 顺序找第一个包含中心点的有效区域（包含边界；重叠时排前面的优先）；
        3) 命中区域内：先查 region.defect_labels（缺陷），再查 region.ok_labels（正常）；
           两边都没有该标签 -> 回退顶层 defect_labels / ok_labels；
        4) 未命中任何区域 -> 直接按顶层 defect_labels / ok_labels；
        5) 顶层两个名单也没有 -> Unknown，由 unknown 字段兜底（skip 或 defect）；
        6) 策略文件读不到/解析失败 -> 调用方退化为"全部标有缺陷"。
        7) 客户图中文标注文字（textFor）：命中区域的 label_texts 优先，其次平铺 label_texts，
           都没有则用兜底 "有缺陷"；文字支持多字符（例：左螺帽缺陷）。

    硬约束：
        - 本策略只影响客户图 out_defect.png 的画法；调试图 out.png 全量画所有检出框；
        - stdout 的检出行永远全量打印（末尾追加 defect=0/1 region=区域序号），
          业务层靠它统计 count / top_label / 写 result_txt；
        - 同一区域同时写进 defect 与 ok 时，defect 优先（先查 defect）。
*/

#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"

namespace label_policy
{

enum class Action
{
    Defect,
    Ok,
    Unknown
};

struct Decision
{
    Action action      = Action::Unknown;
    int    regionIndex = 0;   // 0=未命中区域；1..N 对应 regions 数组下标+1
};

class Policy
{
public:
    struct Region
    {
        std::string           name;
        float                 x1    = 0.0f;
        float                 y1    = 0.0f;
        float                 x2    = 0.0f;
        float                 y2    = 0.0f;
        bool                  valid = false;
        std::set<std::string> defect;
        std::set<std::string> ok;
        std::map<std::string, std::string> texts;  // 标签 -> 中文标注文字（区域级优先）
    };

    // 读不到文件 / 解析失败返回 false；此时 main 会退化为"全部标有缺陷"
    bool load(const char* path)
    {
        loaded_          = false;
        defect_.clear();
        ok_.clear();
        texts_.clear();
        regions_.clear();
        warnings_.clear();
        unknownAsDefect_ = false;
        minConfDefect_   = 0.0f;
        minConfResult_   = 0.0f;

        if (path == nullptr || path[0] == '\0')
        {
            return false;
        }

        std::ifstream ifs(path, std::ios::in | std::ios::binary);
        if (!ifs.is_open())
        {
            return false;
        }
        std::ostringstream oss;
        oss << ifs.rdbuf();
        const std::string text = oss.str();
        if (text.empty())
        {
            return false;
        }

        nlohmann::json j;
        try
        {
            j = nlohmann::json::parse(text);
        }
        catch (const std::exception& e)
        {
            warnings_.push_back(std::string("策略 JSON 解析失败：") + e.what());
            return false;
        }

        if (!j.is_object())
        {
            warnings_.push_back("策略 JSON 顶层不是对象");
            return false;
        }

        readLabels(j, "defect_labels", defect_);
        readLabels(j, "ok_labels", ok_);
        readTexts(j, "label_texts", texts_, warnings_, "顶层");

        if (j.contains("unknown") && j["unknown"].is_string())
        {
            unknownAsDefect_ = (j["unknown"].get<std::string>() == "defect");
        }
        if (j.contains("min_confidence_defect") && j["min_confidence_defect"].is_number())
        {
            minConfDefect_ = j["min_confidence_defect"].get<float>();
        }
        if (j.contains("min_confidence_result") && j["min_confidence_result"].is_number())
        {
            minConfResult_ = j["min_confidence_result"].get<float>();
        }

        if (j.contains("regions"))
        {
            if (!j["regions"].is_array())
            {
                warnings_.push_back("regions 不是数组，已忽略");
            }
            else
            {
                const nlohmann::json& arr = j["regions"];
                for (size_t i = 0; i < arr.size(); ++i)
                {
                    Region r;
                    r.name = "R" + std::to_string(i + 1);
                    const std::string prefix = "regions[" + std::to_string(i + 1) + "]";

                    if (!arr[i].is_object())
                    {
                        warnings_.push_back(prefix + " 不是对象，已忽略");
                        regions_.push_back(r);
                        continue;
                    }

                    const nlohmann::json& rj = arr[i];
                    if (rj.contains("name") && rj["name"].is_string() &&
                        !rj["name"].get<std::string>().empty())
                    {
                        r.name = rj["name"].get<std::string>();
                    }

                    bool rectOk = false;
                    if (rj.contains("rect") && rj["rect"].is_array() &&
                        rj["rect"].size() == 4)
                    {
                        const nlohmann::json& a = rj["rect"];
                        bool   allNums = true;
                        double v[4]    = {0.0, 0.0, 0.0, 0.0};
                        for (size_t k = 0; k < 4; ++k)
                        {
                            if (!a[k].is_number())
                            {
                                allNums = false;
                                break;
                            }
                            v[k] = a[k].get<double>();
                        }
                        if (allNums && v[0] >= 0.0 && v[1] >= 0.0 && v[2] <= 100.0 &&
                            v[3] <= 100.0 && v[0] < v[2] && v[1] < v[3])
                        {
                            r.x1    = (float)v[0];
                            r.y1    = (float)v[1];
                            r.x2    = (float)v[2];
                            r.y2    = (float)v[3];
                            rectOk  = true;
                        }
                    }

                    if (!rectOk)
                    {
                        warnings_.push_back("区域 " + r.name +
                                            " 的 rect 无效（需 [x1,y1,x2,y2]，"
                                            "0≤x1<x2≤100、0≤y1<y2≤100，单位为原图宽高的百分比）");
                        regions_.push_back(r);
                        continue;
                    }

                    r.valid = true;
                    readLabels(rj, "defect_labels", r.defect);
                    readLabels(rj, "ok_labels", r.ok);
                    readTexts(rj, "label_texts", r.texts, warnings_, "区域 " + r.name);
                    regions_.push_back(r);
                }
            }
        }

        loaded_ = true;
        return true;
    }

    bool   loaded() const { return loaded_; }
    size_t defectCount() const { return defect_.size(); }
    size_t okCount() const { return ok_.size(); }
    float  minConfDefect() const { return minConfDefect_; }
    float  minConfResult() const { return minConfResult_; }
    bool   unknownAsDefect() const { return unknownAsDefect_; }
    size_t regionCount() const { return regions_.size(); }

    const std::vector<Region>& regions() const { return regions_; }
    const std::vector<std::string>& warnings() const { return warnings_; }

    // 兼容旧调用：只看顶层名单，不看区域
    Action actionOf(const char* label) const
    {
        if (label == nullptr || label[0] == '\0')
        {
            return Action::Unknown;
        }
        return defaultAction(std::string(label));
    }

    /*
        带框中心点（原图宽高百分比 0~100）的判定：
        regionIndex=0 表示中心点不在任何有效区域内；否则为命中的区域序号（1 起）。
    */
    Decision decide(const char* label, float cxPercent, float cyPercent) const
    {
        Decision d;
        if (label == nullptr || label[0] == '\0')
        {
            return d;
        }

        const std::string key(label);
        for (size_t i = 0; i < regions_.size(); ++i)
        {
            const Region& r = regions_[i];
            if (!r.valid)
            {
                continue;
            }
            if (cxPercent >= r.x1 && cxPercent <= r.x2 &&
                cyPercent >= r.y1 && cyPercent <= r.y2)
            {
                d.regionIndex = (int)i + 1;
                if (r.defect.count(key) != 0)
                {
                    d.action = Action::Defect;
                }
                else if (r.ok.count(key) != 0)
                {
                    d.action = Action::Ok;
                }
                else
                {
                    // 区域内未列该标签 -> 回退机位/全局默认名单
                    d.action = defaultAction(key);
                }
                return d;
            }
        }

        d.action      = defaultAction(key);
        d.regionIndex = 0;
        return d;
    }

    /*
        取客户图上该缺陷框要写的中文标注文字：
          1) 命中区域的 label_texts 里有该标签 -> 用它；
          2) 否则平铺 label_texts（由 ai_service 合并：机位级覆盖全局默认）里有 -> 用它；
          3) 都没有 -> 兜底 "有缺陷"。
    */
    std::string textFor(const char* label, int regionIndex) const
    {
        if (label == nullptr || label[0] == '\0')
        {
            return std::string("有缺陷");
        }
        const std::string key(label);
        if (regionIndex >= 1 && (size_t)regionIndex <= regions_.size())
        {
            const Region& r = regions_[(size_t)regionIndex - 1];
            std::map<std::string, std::string>::const_iterator it = r.texts.find(key);
            if (it != r.texts.end() && !it->second.empty())
            {
                return it->second;
            }
        }
        std::map<std::string, std::string>::const_iterator it = texts_.find(key);
        if (it != texts_.end() && !it->second.empty())
        {
            return it->second;
        }
        return std::string("有缺陷");
    }

private:
    static void readLabels(const nlohmann::json& obj, const char* key,
                           std::set<std::string>& out)
    {
        if (!obj.contains(key) || !obj[key].is_array())
        {
            return;
        }
        for (size_t i = 0; i < obj[key].size(); ++i)
        {
            if (obj[key][i].is_string())
            {
                out.insert(obj[key][i].get<std::string>());
            }
        }
    }

    static void readTexts(const nlohmann::json& obj, const char* key,
                          std::map<std::string, std::string>& out,
                          std::vector<std::string>& warnings,
                          const std::string& ctx)
    {
        if (!obj.contains(key))
        {
            return;
        }
        if (!obj[key].is_object())
        {
            warnings.push_back(ctx + " 的 " + key + " 不是对象，已忽略");
            return;
        }
        const nlohmann::json& m = obj[key];
        for (nlohmann::json::const_iterator it = m.begin(); it != m.end(); ++it)
        {
            if (it.key().empty())
            {
                continue;
            }
            if (!it.value().is_string())
            {
                warnings.push_back(ctx + " 的 " + key + "." + it.key() + " 不是字符串，已忽略");
                continue;
            }
            const std::string t = it.value().get<std::string>();
            if (t.empty())
            {
                warnings.push_back(ctx + " 的 " + key + "." + it.key() + " 为空，已忽略");
                continue;
            }
            out[it.key()] = t;
        }
    }

    Action defaultAction(const std::string& key) const
    {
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

    std::set<std::string>          defect_;
    std::set<std::string>          ok_;
    std::map<std::string, std::string> texts_;
    std::vector<Region>            regions_;
    std::vector<std::string>       warnings_;
    bool                           loaded_          = false;
    bool                           unknownAsDefect_ = false;
    float                          minConfDefect_   = 0.0f;
    float                          minConfResult_   = 0.0f;
};

} // namespace label_policy

#endif // RKNN_YOLOV5_LABEL_POLICY_H
