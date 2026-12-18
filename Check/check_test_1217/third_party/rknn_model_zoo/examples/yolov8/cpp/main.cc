// Copyright (c) 2023 by Rockchip Electronics Co., Ltd. All Rights Reserved.
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

/*-------------------------------------------
                Includes
-------------------------------------------*/
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <set>
#include <string>
#include <vector>

#include "yolov8.h"
#include "image_utils.h"
#include "file_utils.h"
#include "defect_label.h"
#include "label_policy.h"
#include "image_drawing.h"

#if defined(RV1106_1103) 
    #include "dma_alloc.hpp"
#endif

/*-------------------------------------------
                  未配置标签告警
  同一标签只提示一次，避免每帧每框刷屏。
  正常情况下不会触发——只有标签名拼错或模型升级新增了类才会走到这里。
-------------------------------------------*/
static void warnUnknownLabel(const char *name)
{
    static std::set<std::string> warned;

    if (name == nullptr || name[0] == '\0')
    {
        return;
    }
    if (warned.insert(std::string(name)).second)
    {
        printf("[policy] 警告：标签 \"%s\" 既不在 defect_labels 也不在 ok_labels，已跳过（检查拼写）\n",
               name);
    }
}

/*-------------------------------------------
        中文标注字形缺失告警（同一文字只提示一次）
-------------------------------------------*/
static void warnMissingGlyph(const std::string& text)
{
    static std::set<std::string> warned;
    if (warned.insert(text).second)
    {
        printf("[policy] 警告：中文标注 \"%s\" 含未内置字形，已改用「有缺陷」"
               "（需在 defect_label.h 补充字形后重编 demo）\n", text.c_str());
    }
}

/*-------------------------------------------
                  Main Function
-------------------------------------------*/
int main(int argc, char **argv)
{
    if (argc < 3)
    {
        printf("%s <model_path> <image_path> [policy_json] [labels_txt]\n", argv[0]);
        return -1;
    }

    const char *model_path = argv[1];
    const char *image_path = argv[2];

    /*
        第三个参数可选：标签策略文件。
        不传时用工作目录下的 ./defect_policy.json；都没有则退化为"全部标有缺陷"。
    */
    const char *policy_path = (argc >= 4) ? argv[3] : "./defect_policy.json";

    /*
        第四个参数可选：类别名文件（每行一个类名，顺序与模型输出一致）。
        不传就用 cwd 下的 ./model/coco_80_labels_list.txt（与旧行为一致）。
        按机位/按模型配置在 defect_policy.json 里写 labels 路径，由 ai_service 传进来。
    */
    const char *label_path = (argc >= 5) ? argv[4] : nullptr;

    /*
        输出图片格式、编码参数与客户图字号（由 ai_service 通过环境变量传入；
        单独手工运行默认 jpg + 质量 100 + 字号自动）：
          CHECK_RESULT_FORMAT       调试图格式：png 或 jpg/jpeg（默认 jpg）
          CHECK_RESULT_JPEG_QUALITY 调试图 JPEG 质量 1~100（默认 100）
          CHECK_DEFECT_FORMAT       客户图格式：png 或 jpg/jpeg（默认 jpg）
          CHECK_DEFECT_JPEG_QUALITY 客户图 JPEG 质量 1~100（默认 100）
          CHECK_DEFECT_FONT_SIZE    客户图中文单字像素高度（默认 0=自动：宽≥1280 时 64，否则 32；
                                    可设 16~512，建议 32 的整数倍）
        注意：格式决定落盘文件扩展名，jpg 输出为 out.jpg / out_defect.jpg。
    */
    auto envInt = [](const char *name, int defVal, int lo, int hi) -> int {
        const char *v = ::getenv(name);
        if (v == nullptr || v[0] == '\0') return defVal;
        int n = ::atoi(v);
        if (n < lo) n = lo;
        if (n > hi) n = hi;
        return n;
    };
    auto normalizeFmt = [](const char *v, const char *defVal) -> std::string {
        if (v == nullptr || v[0] == '\0') return std::string(defVal);
        std::string f(v);
        for (size_t i = 0; i < f.size(); ++i) {
            if (f[i] >= 'A' && f[i] <= 'Z') f[i] = (char)(f[i] - 'A' + 'a');
        }
        if (f == "jpeg" || f == "jpg") return std::string("jpg");
        if (f == "png") return std::string("png");
        return std::string(defVal);
    };
    const std::string resultFormat = normalizeFmt(::getenv("CHECK_RESULT_FORMAT"), "jpg");
    const std::string defectFormat = normalizeFmt(::getenv("CHECK_DEFECT_FORMAT"), "jpg");
    const int resultJpegQuality = envInt("CHECK_RESULT_JPEG_QUALITY", 100, 1, 100);
    const int defectJpegQuality = envInt("CHECK_DEFECT_JPEG_QUALITY", 100, 1, 100);
    int defectFontPx = envInt("CHECK_DEFECT_FONT_SIZE", 0, 0, 512);
    if (defectFontPx > 0 && defectFontPx < 16)
    {
        defectFontPx = 16;
    }
    const std::string resultOutPath = std::string("out.") + resultFormat;
    const std::string defectOutPath = std::string("out_defect.") + defectFormat;

    int ret;
    rknn_app_context_t rknn_app_ctx;
    memset(&rknn_app_ctx, 0, sizeof(rknn_app_context_t));

    /*
        原始像素副本：要在同一张图上产出两种标注结果，画完第一张后必须能还原。
        必须声明在所有 goto 之前——C++ 不允许 goto 跳过带初始化的变量声明。
    */
    std::vector<unsigned char> pristine;

    // 每个检出框的判定结果（含区域 ROI）；声明在 goto 之前，避免跳过初始化
    std::vector<label_policy::Decision> decisions;

    /*
        标签策略：同样必须在所有 goto 之前构造（带初始化的声明不能被 goto 跳过）。
        读不到策略文件时不报错，只退化——离线手工跑 demo 也能用。
    */
    label_policy::Policy policy;
    const bool policyOk = policy.load(policy_path);
    for (size_t wi = 0; wi < policy.warnings().size(); ++wi)
    {
        printf("[policy] 警告：%s\n", policy.warnings()[wi].c_str());
    }
    if (policyOk)
    {
        printf("[policy] 已加载 %s：缺陷类 %zu 个，正常类 %zu 个，区域 %zu 个\n",
               policy_path, policy.defectCount(), policy.okCount(), policy.regionCount());
    }
    else
    {
        printf("[policy] 未找到或无法解析 %s，退化为「全部标有缺陷」\n", policy_path);
    }

    if (init_post_process(label_path) != 0)
    {
        printf("[policy] 标签文件加载失败：%s（类别名会显示为 null）\n",
               label_path ? label_path : "./model/coco_80_labels_list.txt");
    }

    ret = init_yolov8_model(model_path, &rknn_app_ctx);
    if (ret != 0)
    {
        printf("init_yolov8_model fail! ret=%d model_path=%s\n", ret, model_path);
        goto out;
    }

    image_buffer_t src_image;
    memset(&src_image, 0, sizeof(image_buffer_t));
    ret = read_image(image_path, &src_image);

#if defined(RV1106_1103) 
    //RV1106 rga requires that input and output bufs are memory allocated by dma
    ret = dma_buf_alloc(RV1106_CMA_HEAP_PATH, src_image.size, &rknn_app_ctx.img_dma_buf.dma_buf_fd, 
                       (void **) & (rknn_app_ctx.img_dma_buf.dma_buf_virt_addr));
    memcpy(rknn_app_ctx.img_dma_buf.dma_buf_virt_addr, src_image.virt_addr, src_image.size);
    dma_sync_cpu_to_device(rknn_app_ctx.img_dma_buf.dma_buf_fd);
    free(src_image.virt_addr);
    src_image.virt_addr = (unsigned char *)rknn_app_ctx.img_dma_buf.dma_buf_virt_addr;
    src_image.fd = rknn_app_ctx.img_dma_buf.dma_buf_fd;
    rknn_app_ctx.img_dma_buf.size = src_image.size;
#endif

    if (ret != 0)
    {
        printf("read image fail! ret=%d image_path=%s\n", ret, image_path);
        goto out;
    }

    object_detect_result_list od_results;

    ret = inference_yolov8_model(&rknn_app_ctx, &src_image, &od_results);
    if (ret != 0)
    {
        printf("init_yolov8_model fail! ret=%d\n", ret);
        goto out;
    }

    // 留一份原始像素，画完"标签+置信度"那张后还原
    if (src_image.virt_addr != NULL && src_image.size > 0)
    {
        pristine.assign(src_image.virt_addr, src_image.virt_addr + src_image.size);
    }

    /*
        调试图 out.<result_format>（默认 out.jpg）：全量画，不受 defect/ok 名单影响。
        技术人员的图要能反映模型"第一时间的真实输出"，名单过滤只作用在客户图上。
        配置了区域（ROI）时，在调试图上用绿色框标出区域范围（R1/R2...），
        便于核对区域坐标；客户图 out_defect.<result_defect_format> 不会画这些绿框。
    */
    if (policyOk && src_image.width > 0 && src_image.height > 0)
    {
        const std::vector<label_policy::Policy::Region>& rs = policy.regions();
        for (size_t ri = 0; ri < rs.size(); ++ri)
        {
            const label_policy::Policy::Region& r = rs[ri];
            if (!r.valid)
            {
                continue;
            }
            const int rx1 = (int)(r.x1 * src_image.width / 100.0 + 0.5);
            const int ry1 = (int)(r.y1 * src_image.height / 100.0 + 0.5);
            const int rx2 = (int)(r.x2 * src_image.width / 100.0 + 0.5);
            const int ry2 = (int)(r.y2 * src_image.height / 100.0 + 0.5);
            if (rx2 <= rx1 || ry2 <= ry1)
            {
                continue;
            }
            draw_rectangle(&src_image, rx1, ry1, rx2 - rx1, ry2 - ry1, COLOR_GREEN, 3);
            char rtag[16];
            snprintf(rtag, sizeof(rtag), "R%zu", ri + 1);
            draw_text(&src_image, rtag, rx1 + 4, ry1 + 4, COLOR_GREEN, 10);
        }
    }

    // 先对每个检出框算好判定（含区域），供 stdout 和客户图共用同一结果
    decisions.assign((size_t)od_results.count, label_policy::Decision());

    char text[256];
    for (int i = 0; i < od_results.count; i++)
    {
        object_detect_result *det_result = &(od_results.results[i]);
        const char *det_name = coco_cls_to_name(det_result->cls_id);

        label_policy::Decision dec;
        if (policyOk)
        {
            const float cxPct = (src_image.width > 0)
                                    ? (float)(100.0 * (det_result->box.left + det_result->box.right) * 0.5 / src_image.width)
                                    : 0.0f;
            const float cyPct = (src_image.height > 0)
                                    ? (float)(100.0 * (det_result->box.top + det_result->box.bottom) * 0.5 / src_image.height)
                                    : 0.0f;
            dec = policy.decide(det_name, cxPct, cyPct);
            if (dec.action == label_policy::Action::Unknown && policy.unknownAsDefect())
            {
                dec.action = label_policy::Action::Defect;
            }
        }
        else
        {
            dec.action      = label_policy::Action::Defect;
            dec.regionIndex = 0;
        }
        decisions[(size_t)i] = dec;
        const int isDefect = (dec.action == label_policy::Action::Defect) ? 1 : 0;

        /*
            检出行必须无条件打印：业务层（ai_service）靠它统计 count / top_label、
            写 result_txt。末尾追加 defect=0/1 与 region=区域序号（0=不在任何区域）；
            缺陷框再追加 text=配置的中文标注文字（UTF-8，无空格），供 txt 对账。
            只影响客户图是否画框的判定，检出行本身仍然全量打印。
        */
        std::string defectText;
        if (isDefect)
        {
            defectText = policyOk ? policy.textFor(det_name, dec.regionIndex)
                                  : std::string("有缺陷");
            printf("%s @ (%d %d %d %d) %.3f defect=%d region=%d text=%s\n", det_name,
                   det_result->box.left, det_result->box.top,
                   det_result->box.right, det_result->box.bottom,
                   det_result->prop, isDefect, dec.regionIndex, defectText.c_str());
        }
        else
        {
            printf("%s @ (%d %d %d %d) %.3f defect=%d region=%d\n", det_name,
                   det_result->box.left, det_result->box.top,
                   det_result->box.right, det_result->box.bottom,
                   det_result->prop, isDefect, dec.regionIndex);
        }

        // 调试图自己的置信度下限：默认 0 = 不过滤，与改造前完全一致
        if (det_result->prop < policy.minConfResult())
        {
            continue;
        }

        int x1 = det_result->box.left;
        int y1 = det_result->box.top;
        int x2 = det_result->box.right;
        int y2 = det_result->box.bottom;

        draw_rectangle(&src_image, x1, y1, x2 - x1, y2 - y1, COLOR_BLUE, 3);

        sprintf(text, "%s %.1f%%", coco_cls_to_name(det_result->cls_id), det_result->prop * 100);
        draw_text(&src_image, text, x1, y1 - 20, COLOR_RED, 10);
    }

    write_image_ex(resultOutPath.c_str(), &src_image, resultJpegQuality, 1);

    /*
        第二张图：缺陷标注图（给客户看）。
        按标签策略只画 defect_labels，写 defect_policy.json 配置的中文标注
        （区域 label_texts > 机位/全局 label_texts > 兜底"有缺陷"），
        不写类别名、不写置信度；ok_labels 的框整条不画。
        先还原原始像素，保证这张图上只有必要的框和"有缺陷"。
    */
    if (!pristine.empty() && src_image.virt_addr != NULL)
    {
        memcpy(src_image.virt_addr, pristine.data(), pristine.size());

        // 客户图中文单字像素高度：默认 0=自动（宽≥1280 用 64px，小图 32px）；
        // 也可由 ai.json io.result_defect_font_size 指定任意 16~512px
        const int fontPx = (defectFontPx > 0)
                               ? defectFontPx
                               : ((src_image.width >= 1280) ? 64 : 32);
        const int tagH  = fontPx;

        int drawn     = 0;
        int skippedOk = 0;

        for (int i = 0; i < od_results.count; i++)
        {
            object_detect_result *det_result = &(od_results.results[i]);
            const char *name = coco_cls_to_name(det_result->cls_id);

            /*
                defect_labels -> 画红框 + "有缺陷"
                ok_labels     -> 整条跳过：无框、无类别名、无置信度
                都没配到       -> 告警一次，按 unknown 兜底（默认 skip）
                策略没加载     -> 全部按缺陷画，回到改造前的行为
            */
            const label_policy::Action action =
                policyOk ? decisions[(size_t)i].action : label_policy::Action::Defect;

            if (action == label_policy::Action::Ok)
            {
                ++skippedOk;
                continue;
            }

            if (action == label_policy::Action::Unknown)
            {
                // 走到这里的只有 unknown=skip 的类；unknown=defect 已在前面折算为 Defect
                warnUnknownLabel(name);
                continue;
            }

            // 客户图的置信度下限：默认 0 = 不过滤（与改造前一致）
            if (det_result->prop < policy.minConfDefect())
            {
                continue;
            }

            int x1 = det_result->box.left;
            int y1 = det_result->box.top;
            int x2 = det_result->box.right;
            int y2 = det_result->box.bottom;

            draw_rectangle(&src_image, x1, y1, x2 - x1, y2 - y1, COLOR_RED, 4);

            // 优先画在框上方；上方放不下就放到框内顶部
            int tagY = y1 - tagH - 4;
            if (tagY < 0)
            {
                tagY = y1 + 2;
            }
            // 客户图中文标注：按配置的「标签 -> 中文」映射画（区域优先，其次机位/全局，兜底“有缺陷”）
            const std::string tagText = policyOk
                                            ? policy.textFor(name, decisions[(size_t)i].regionIndex)
                                            : std::string("有缺陷");
            if (!defect_label::drawTextTag(&src_image, tagText.c_str(), x1, tagY, fontPx))
            {
                warnMissingGlyph(tagText);
            }

            ++drawn;
        }

        printf("[policy] 客户图：画出 %d 个缺陷框，跳过 %d 个正常类\n", drawn, skippedOk);

        write_image_ex(defectOutPath.c_str(), &src_image, defectJpegQuality, 1);
    }

out:
    deinit_post_process();

    ret = release_yolov8_model(&rknn_app_ctx);
    if (ret != 0)
    {
        printf("release_yolov8_model fail! ret=%d\n", ret);
    }

    if (src_image.virt_addr != NULL)
    {
#if defined(RV1106_1103) 
        dma_buf_free(rknn_app_ctx.img_dma_buf.size, &rknn_app_ctx.img_dma_buf.dma_buf_fd, 
                rknn_app_ctx.img_dma_buf.dma_buf_virt_addr);
#else
        free(src_image.virt_addr);
#endif
    }

    return 0;
}
