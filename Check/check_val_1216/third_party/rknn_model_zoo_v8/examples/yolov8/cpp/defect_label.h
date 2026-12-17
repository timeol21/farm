#ifndef RKNN_YOLOV5_DEFECT_LABEL_H
#define RKNN_YOLOV5_DEFECT_LABEL_H

/*
    缺陷标注图（给客户看的版本）

    背景：现场换用"所有缺陷都能检出"的新模型后，客户只看"这个位置有缺陷"，
          不需要看到内部类别名与置信度。因此额外产出一张图：
            所有检出的框统一标注为"有缺陷"，不写类别、不写置信度。

    为什么自己画字：rknn_model_zoo 自带的 font.h 只有 95 个 ASCII 字形，
          没有中文字模，draw_text() 画中文会得到空白/乱码。
          这里内嵌 32x32 的"有/缺/陷"点阵（由微软雅黑 26px 栅格化、二值化而来），
          直接按像素写入 RGB888 缓冲，不依赖任何字体文件。
*/

#include <cstring>

#include "common.h"

namespace defect_label {

// U+6709
static const unsigned int kGlyph_6709[32] = {
    0x00000000, 0x00000000, 0x00000000, 0x00060000,
    0x000E0000, 0x000C0000, 0x0FFFFFF0, 0x0FFFFFF0,
    0x00180000, 0x00300000, 0x00700000, 0x007FFF80,
    0x00FFFF80, 0x01E00180, 0x03E00180, 0x07E00180,
    0x0E7FFF80, 0x1C7FFF80, 0x08600180, 0x00600180,
    0x00600180, 0x007FFF80, 0x007FFF80, 0x00600180,
    0x00600180, 0x00600180, 0x00603F80, 0x00603F00,
    0x00000000, 0x00000000, 0x00000000, 0x00000000,
};

// U+7F3A
static const unsigned int kGlyph_7F3A[32] = {
    0x00000000, 0x00000000, 0x00000000, 0x01000C00,
    0x03000C00, 0x03000C00, 0x03FE0C00, 0x07FE0C00,
    0x0660FFE0, 0x0C60FFE0, 0x0C600C60, 0x08600C60,
    0x00600C60, 0x1FFF0C60, 0x0FFE0C60, 0x00600C60,
    0x0061FFF8, 0x0466FFF8, 0x04661C00, 0x04661C00,
    0x04661600, 0x04663200, 0x04663300, 0x04666180,
    0x0466E1C0, 0x07FFC0E0, 0x07FF8070, 0x00070030,
    0x00000000, 0x00000000, 0x00000000, 0x00000000,
};

// U+9677
static const unsigned int kGlyph_9677[32] = {
    0x00000000, 0x00000000, 0x00000000, 0x00000000,
    0x00006000, 0x07F0E000, 0x07F0C000, 0x0431FFC0,
    0x0461FFC0, 0x046301C0, 0x04670380, 0x04CE0700,
    0x04C40600, 0x04C0E000, 0x04C7E7E0, 0x046607E0,
    0x04260060, 0x04360060, 0x04360060, 0x0437E7E0,
    0x0437E7E0, 0x07F60060, 0x07E60060, 0x04060060,
    0x04060060, 0x0407FFE0, 0x0407FFE0, 0x04060060,
    0x00000000, 0x00000000, 0x00000000, 0x00000000,
};

// 在 RGB888 图上填充实心矩形（越界自动裁剪）
static void fillRect(image_buffer_t* img, int x, int y, int w, int h, unsigned int color)
{
    if (img == nullptr || img->virt_addr == nullptr || img->format != IMAGE_FORMAT_RGB888)
    {
        return;
    }

    const unsigned char r = (unsigned char)((color >> 16) & 0xFF);
    const unsigned char g = (unsigned char)((color >> 8) & 0xFF);
    const unsigned char b = (unsigned char)(color & 0xFF);

    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > img->width ? img->width : x + w;
    int y1 = y + h > img->height ? img->height : y + h;

    for (int py = y0; py < y1; ++py)
    {
        unsigned char* row = img->virt_addr + (size_t)py * img->width * 3;
        for (int px = x0; px < x1; ++px)
        {
            unsigned char* p = row + (size_t)px * 3;
            p[0] = r;
            p[1] = g;
            p[2] = b;
        }
    }
}

// 画一个 32x32 点阵字，scale 为整数放大倍数
static void drawGlyph(image_buffer_t* img, const unsigned int* mask, int x, int y, int scale,
                      unsigned int color)
{
    if (mask == nullptr)
    {
        return;
    }
    if (scale < 1)
    {
        scale = 1;
    }

    const unsigned char r = (unsigned char)((color >> 16) & 0xFF);
    const unsigned char g = (unsigned char)((color >> 8) & 0xFF);
    const unsigned char b = (unsigned char)(color & 0xFF);

    for (int gy = 0; gy < 32; ++gy)
    {
        const unsigned int bits = mask[gy];
        if (bits == 0)
        {
            continue;
        }
        for (int gx = 0; gx < 32; ++gx)
        {
            if ((bits & (1u << (31 - gx))) == 0)
            {
                continue;
            }
            fillRect(img, x + gx * scale, y + gy * scale, scale, scale,
                     ((unsigned int)r << 16) | ((unsigned int)g << 8) | b);
        }
    }
}

/*
    在 (x, y) 处画"有缺陷"标签：白底 + 红字，避免深色画面上看不清。
    整块尺寸 = 3 个 32x32 字 + 边距，实际宽度 = 96*scale + 4
*/
static void drawDefectTag(image_buffer_t* img, int x, int y, int scale)
{
    static const unsigned int* const kGlyphs[3] = { kGlyph_6709, kGlyph_7F3A, kGlyph_9677 };

    if (scale < 1)
    {
        scale = 1;
    }

    const int step = 32 * scale;
    const int tagW = step * 3;
    const int tagH = step;

    // 贴边修正：保证整块标签落在画面内
    if (x + tagW + 4 > img->width)
    {
        x = img->width - tagW - 4;
    }
    if (x < 0)
    {
        x = 0;
    }
    if (y < 0)
    {
        y = 0;
    }

    fillRect(img, x - 2, y - 2, tagW + 4, tagH + 4, 0x00FFFFFFu);

    for (int i = 0; i < 3; ++i)
    {
        drawGlyph(img, kGlyphs[i], x + i * step, y, scale, 0x00FF0000u);
    }
}

} // namespace defect_label

#endif // RKNN_YOLOV5_DEFECT_LABEL_H
