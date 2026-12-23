#ifndef RKNN_YOLOV8_DEFECT_LABEL_H
#define RKNN_YOLOV8_DEFECT_LABEL_H

/*
    客户图（out_defect.*）中文缺陷标注（可配置文字、可配置字号）。

    背景：
      - rknn_model_zoo 自带 font.h 只有 95 个 ASCII 字形，draw_text() 不能画中文；
      - 这里内嵌 32x32 点阵字模（微软雅黑 26px 栅格化、二值化），按 UTF-8 解码后直接写 RGB888 像素，
        不依赖字体文件；
      - 标注文字来自 defect_policy.json 的 label_texts（区域级 > 机位级 > 全局 > 兜底“有缺陷”）；
      - 每字绘制大小由字号 fontPx（像素高度）决定，可任意放大（来自 ai.json io.result_defect_font_size）；
        32 的整数倍为最佳无阶梯效果（64/96/128/160/192/224）。
      - 本文件当前内置字形：有缺陷螺纹胶圈左帽右环铁皮片内嵌丝卡簧；
        若配置了未内置的字，会告警并退化为画“有缺陷”，需要新字时在 kGlyphs 表补字形并重编 demo。
      - 主流程调用 drawTextTag()；drawDefectTag() 保留为固定“有缺陷”的兼容入口。
*/

#include <cstring>
#include <string>

#include "common.h"

namespace defect_label {

// U+6709  有
static const unsigned int kGlyph_6709[32] = {
    0x00000000u, 0x00000000u, 0x00000000u, 0x00060000u,
    0x000E0000u, 0x000C0000u, 0x0FFFFFF0u, 0x0FFFFFF0u,
    0x00180000u, 0x00300000u, 0x00700000u, 0x007FFF80u,
    0x00FFFF80u, 0x01E00180u, 0x03E00180u, 0x07E00180u,
    0x0E7FFF80u, 0x1C7FFF80u, 0x08600180u, 0x00600180u,
    0x00600180u, 0x007FFF80u, 0x007FFF80u, 0x00600180u,
    0x00600180u, 0x00600180u, 0x00603F80u, 0x00603F00u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
};

// U+7F3A  缺
static const unsigned int kGlyph_7F3A[32] = {
    0x00000000u, 0x00000000u, 0x00000000u, 0x01000C00u,
    0x03000C00u, 0x03000C00u, 0x03FE0C00u, 0x07FE0C00u,
    0x0660FFE0u, 0x0C60FFE0u, 0x0C600C60u, 0x08600C60u,
    0x00600C60u, 0x1FFF0C60u, 0x0FFE0C60u, 0x00600C60u,
    0x0061FFF8u, 0x0466FFF8u, 0x04661C00u, 0x04661C00u,
    0x04661600u, 0x04663200u, 0x04663300u, 0x04666180u,
    0x0466E1C0u, 0x07FFC0E0u, 0x07FF8070u, 0x00070030u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
};

// U+9677  陷
static const unsigned int kGlyph_9677[32] = {
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
    0x00006000u, 0x07F0E000u, 0x07F0C000u, 0x0631FFC0u,
    0x0661FFC0u, 0x066301C0u, 0x06670380u, 0x06CE0700u,
    0x06C40600u, 0x06C0E000u, 0x06C7E7E0u, 0x066607E0u,
    0x06260060u, 0x06360060u, 0x06360060u, 0x0637E7E0u,
    0x0637E7E0u, 0x07F60060u, 0x07E60060u, 0x06060060u,
    0x06060060u, 0x0607FFE0u, 0x0607FFE0u, 0x06060060u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
};

// U+87BA  螺
static const unsigned int kGlyph_87BA[32] = {
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
    0x00800000u, 0x0083FFF0u, 0x0083FFF0u, 0x00830C30u,
    0x0FF3FFF0u, 0x0FF31C70u, 0x0C930C30u, 0x0C930C30u,
    0x0C93FFF0u, 0x0C93FFF0u, 0x0C9030C0u, 0x0C90C1C0u,
    0x0FF3FF00u, 0x0FF1FC80u, 0x0C80F0C0u, 0x0093C0E0u,
    0x0093FFF0u, 0x0098CC10u, 0x01F84D00u, 0x0FF9CDC0u,
    0x1F0B8C60u, 0x00060C38u, 0x0004F810u, 0x00007000u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
};

// U+7EB9  纹
static const unsigned int kGlyph_7EB9[32] = {
    0x00000000u, 0x00000000u, 0x00000000u, 0x00C01000u,
    0x00C03800u, 0x01801800u, 0x01800C00u, 0x03000C00u,
    0x0307FFF0u, 0x0607FFF0u, 0x063100C0u, 0x0C3180C0u,
    0x0FE180C0u, 0x0FE18180u, 0x00C0C180u, 0x0180C300u,
    0x03006300u, 0x07F86600u, 0x07F03E00u, 0x00003C00u,
    0x00001C00u, 0x00387E00u, 0x03F8E700u, 0x0FC1C380u,
    0x0C0781E0u, 0x001E0070u, 0x00080030u, 0x00000000u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
};

// U+80F6  胶
static const unsigned int kGlyph_80F6[32] = {
    0x00000000u, 0x00000000u, 0x00000000u, 0x00001000u,
    0x00001800u, 0x07F01C00u, 0x07F00C00u, 0x0637FFF0u,
    0x0633FFF0u, 0x06300000u, 0x06304300u, 0x07F0C380u,
    0x07F1C1C0u, 0x063380E0u, 0x06370070u, 0x0636C1A0u,
    0x0630C180u, 0x0630C380u, 0x07F06300u, 0x07F06700u,
    0x06303600u, 0x06303E00u, 0x06301C00u, 0x06303E00u,
    0x0C30F700u, 0x0C31E3C0u, 0x0DF780F0u, 0x08E60020u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
};

// U+5708  圈
static const unsigned int kGlyph_5708[32] = {
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
    0x07FFFFE0u, 0x07FFFFE0u, 0x06218460u, 0x06318C60u,
    0x06119860u, 0x06FFFF60u, 0x067FFE60u, 0x06060060u,
    0x07FFFFE0u, 0x06FFFF60u, 0x06181860u, 0x06381C60u,
    0x067FFE60u, 0x07F837E0u, 0x07903160u, 0x0611E060u,
    0x06100660u, 0x06180660u, 0x061FFC60u, 0x0607F060u,
    0x06000060u, 0x07FFFFE0u, 0x07FFFFE0u, 0x06000060u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
};

// U+5DE6  左
static const unsigned int kGlyph_5DE6[32] = {
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
    0x000C0000u, 0x000C0000u, 0x000C0000u, 0x000C0000u,
    0x0FFFFFF0u, 0x0FFFFFF0u, 0x00180000u, 0x00180000u,
    0x00300000u, 0x00300000u, 0x00700000u, 0x007FFFE0u,
    0x007FFFE0u, 0x00C06000u, 0x01C06000u, 0x01806000u,
    0x03806000u, 0x03006000u, 0x06006000u, 0x0E006000u,
    0x1C006000u, 0x08FFFFF0u, 0x00FFFFF0u, 0x00000000u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
};

// U+5E3D  帽
static const unsigned int kGlyph_5E3D[32] = {
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
    0x00800000u, 0x0083FFF0u, 0x0083FFF0u, 0x00830030u,
    0x0FFB7FB0u, 0x0FFB7F30u, 0x0C9B0030u, 0x0C9B7FB0u,
    0x0C9B7F30u, 0x0C980000u, 0x0C980000u, 0x0C99FFE0u,
    0x0C99FFE0u, 0x0C998060u, 0x0C99FFE0u, 0x0C99FFE0u,
    0x0CF98060u, 0x0CF1FFE0u, 0x0C81FFE0u, 0x00818060u,
    0x00818060u, 0x0081FFE0u, 0x0081FFE0u, 0x00818060u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
};

// U+53F3  右
static const unsigned int kGlyph_53F3[32] = {
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
    0x00010000u, 0x00030000u, 0x00030000u, 0x00070000u,
    0x0FFFFFF0u, 0x0FFFFFF0u, 0x000C0000u, 0x00180000u,
    0x00380000u, 0x00300000u, 0x00700000u, 0x00FFFFC0u,
    0x01FFFFC0u, 0x03E000C0u, 0x07E000C0u, 0x0F6000C0u,
    0x0E6000C0u, 0x046000C0u, 0x006000C0u, 0x006000C0u,
    0x006000C0u, 0x007FFFC0u, 0x007FFFC0u, 0x006000C0u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
};

// U+73AF  环
static const unsigned int kGlyph_73AF[32] = {
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
    0x00000000u, 0x0FFBFFF0u, 0x0FFBFFF0u, 0x01801800u,
    0x01803000u, 0x01803000u, 0x01803000u, 0x01806000u,
    0x0FF87800u, 0x0FF8FA00u, 0x0180DF00u, 0x01819B80u,
    0x01819980u, 0x018318C0u, 0x01B718E0u, 0x01FE1860u,
    0x0FCC1870u, 0x1E1C1830u, 0x08081810u, 0x00001800u,
    0x00001800u, 0x00001800u, 0x00001800u, 0x00001800u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
};

// U+94C1  铁
static const unsigned int kGlyph_94C1[32] = {
    0x00000000u, 0x00000000u, 0x00000000u, 0x01800C00u,
    0x01800C00u, 0x03018C00u, 0x03018C00u, 0x03F98C00u,
    0x07F38C00u, 0x0603FFF0u, 0x0C03FFF0u, 0x0C070C00u,
    0x0FF60C00u, 0x07F60C00u, 0x01800C00u, 0x01800C00u,
    0x0187FFF8u, 0x0FFFFFF0u, 0x0FF01E00u, 0x01801E00u,
    0x01801E00u, 0x01803300u, 0x01887300u, 0x01B8E180u,
    0x01F1C0C0u, 0x01C380E0u, 0x01070070u, 0x00060010u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
};

// U+76AE  皮
static const unsigned int kGlyph_76AE[32] = {
    0x00000000u, 0x00000000u, 0x00000000u, 0x0000C000u,
    0x0000C000u, 0x0000C000u, 0x03FFFFF0u, 0x03FFFFF0u,
    0x0300C060u, 0x0300C060u, 0x0300C060u, 0x0300C020u,
    0x0300C000u, 0x03FFFFC0u, 0x03FFFFC0u, 0x03300180u,
    0x03180180u, 0x03180300u, 0x030C0700u, 0x030E0E00u,
    0x03071C00u, 0x0303B800u, 0x0601F000u, 0x0601F000u,
    0x060FBE00u, 0x0C3E0FC0u, 0x0DF803F0u, 0x08C00070u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
};

// U+5185  内
static const unsigned int kGlyph_5185[32] = {
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
    0x00018000u, 0x00018000u, 0x00018000u, 0x00018000u,
    0x03FFFFC0u, 0x03FFFFC0u, 0x030180C0u, 0x030180C0u,
    0x030180C0u, 0x030380C0u, 0x0303C0C0u, 0x0307E0C0u,
    0x030E70C0u, 0x031C38C0u, 0x03381CC0u, 0x03F006C0u,
    0x034002C0u, 0x030000C0u, 0x030000C0u, 0x030000C0u,
    0x030000C0u, 0x03001FC0u, 0x03001F80u, 0x00000000u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
};

// U+5D4C  嵌
static const unsigned int kGlyph_5D4C[32] = {
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
    0x00018000u, 0x030180C0u, 0x030180C0u, 0x030180C0u,
    0x03FFFFC0u, 0x03FFFFC0u, 0x00001040u, 0x03063000u,
    0x03063000u, 0x03063FF0u, 0x0FFFBFF0u, 0x0FFFE030u,
    0x03066430u, 0x0306C460u, 0x0306C460u, 0x03FE4E00u,
    0x03FE0E00u, 0x03060F00u, 0x03061B00u, 0x03061980u,
    0x030630C0u, 0x03FEE0E0u, 0x03FFC070u, 0x03018010u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
};

// U+4E1D  丝
static const unsigned int kGlyph_4E1D[32] = {
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
    0x00000000u, 0x00200400u, 0x00700E00u, 0x00600C00u,
    0x00C01800u, 0x01C41840u, 0x018630E0u, 0x030C21C0u,
    0x070C6180u, 0x0FF8FF00u, 0x0FF1FF00u, 0x00318600u,
    0x00600C00u, 0x00C01800u, 0x01803000u, 0x039C73E0u,
    0x07FCFFE0u, 0x07807000u, 0x00000000u, 0x00000000u,
    0x00000000u, 0x0FFFFFF0u, 0x0FFFFFF0u, 0x00000000u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
};

// U+7247  片
static const unsigned int kGlyph_7247[32] = {
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
    0x00001C00u, 0x00C01C00u, 0x00C01C00u, 0x00C01C00u,
    0x00C01C00u, 0x00C01C00u, 0x00C01C00u, 0x00FFFFF0u,
    0x00FFFFF0u, 0x00C00000u, 0x00C00000u, 0x00C00000u,
    0x00C00000u, 0x00FFFE00u, 0x00FFFE00u, 0x00C00600u,
    0x00C00600u, 0x01C00600u, 0x01800600u, 0x01800600u,
    0x03000600u, 0x07000600u, 0x0E000600u, 0x04000600u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
};

// U+5361  卡
static const unsigned int kGlyph_5361[32] = {
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
    0x00030000u, 0x00030000u, 0x00030000u, 0x0003FFE0u,
    0x0003FFE0u, 0x00030000u, 0x00030000u, 0x00030000u,
    0x00030000u, 0x0FFFFFF0u, 0x0FFFFFF0u, 0x00000000u,
    0x00030000u, 0x00034000u, 0x0003F000u, 0x00037C00u,
    0x00031F00u, 0x00030780u, 0x000301E0u, 0x00030040u,
    0x00030000u, 0x00030000u, 0x00030000u, 0x00030000u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
};

// U+7C27  簧
static const unsigned int kGlyph_7C27[32] = {
    0x00000000u, 0x00000000u, 0x00000000u, 0x00C03000u,
    0x01803000u, 0x01FF7FF0u, 0x0370E600u, 0x0631C600u,
    0x0C108300u, 0x08100800u, 0x07FFFFE0u, 0x00381C00u,
    0x00100800u, 0x00100800u, 0x0FFFFFF0u, 0x00018000u,
    0x00018000u, 0x01FFFF80u, 0x01818180u, 0x01018080u,
    0x01FFFF80u, 0x01818180u, 0x01018080u, 0x01FFFF80u,
    0x01800180u, 0x00183000u, 0x00F81F00u, 0x0FC003E0u,
    0x0C000060u, 0x00000000u, 0x00000000u, 0x00000000u,
};

struct GlyphEntry {
    unsigned int codepoint;
    const unsigned int* rows;
};

static const GlyphEntry kGlyphs[] = {
    { 0x6709u, kGlyph_6709 },
    { 0x7F3Au, kGlyph_7F3A },
    { 0x9677u, kGlyph_9677 },
    { 0x87BAu, kGlyph_87BA },
    { 0x7EB9u, kGlyph_7EB9 },
    { 0x80F6u, kGlyph_80F6 },
    { 0x5708u, kGlyph_5708 },
    { 0x5DE6u, kGlyph_5DE6 },
    { 0x5E3Du, kGlyph_5E3D },
    { 0x53F3u, kGlyph_53F3 },
    { 0x73AFu, kGlyph_73AF },
    { 0x94C1u, kGlyph_94C1 },
    { 0x76AEu, kGlyph_76AE },
    { 0x5185u, kGlyph_5185 },
    { 0x5D4Cu, kGlyph_5D4C },
    { 0x4E1Du, kGlyph_4E1D },
    { 0x7247u, kGlyph_7247 },
    { 0x5361u, kGlyph_5361 },
    { 0x7C27u, kGlyph_7C27 },
};
static const int kGlyphCount = (int)(sizeof(kGlyphs) / sizeof(kGlyphs[0]));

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

/*
    按 32x32 位图画一个汉字，fontPx = 该字在画面上的像素高度（任意正整数）。
    直接按目标像素反查源字模（最近邻），32 的整数倍时每个源点正好放大成正方形像素块；
    bit31 对应最左列。
*/
static void drawGlyph(image_buffer_t* img, const unsigned int* mask, int x, int y, int fontPx,
                      unsigned int color)
{
    if (mask == nullptr)
    {
        return;
    }
    if (fontPx < 1)
    {
        fontPx = 1;
    }

    const unsigned char r = (unsigned char)((color >> 16) & 0xFF);
    const unsigned char g = (unsigned char)((color >> 8) & 0xFF);
    const unsigned char b = (unsigned char)(color & 0xFF);
    const unsigned int rgb = ((unsigned int)r << 16) | ((unsigned int)g << 8) | b;

    for (int dy = 0; dy < fontPx; ++dy)
    {
        const int sy = (int)((long long)dy * 32 / fontPx);
        const unsigned int bits = mask[sy];
        if (bits == 0)
        {
            continue;
        }
        int dx = 0;
        while (dx < fontPx)
        {
            const int sx = (int)((long long)dx * 32 / fontPx);
            if ((bits & (1u << (31 - sx))) == 0)
            {
                ++dx;
                continue;
            }
            int dxEnd = dx + 1;
            while (dxEnd < fontPx)
            {
                const int sxEnd = (int)((long long)dxEnd * 32 / fontPx);
                if ((bits & (1u << (31 - sxEnd))) == 0)
                {
                    break;
                }
                ++dxEnd;
            }
            fillRect(img, x + dx, y + dy, dxEnd - dx, 1, rgb);
            dx = dxEnd;
        }
    }
}

static const unsigned int* findGlyph(unsigned int cp)
{
    for (int i = 0; i < kGlyphCount; ++i)
    {
        if (kGlyphs[i].codepoint == cp)
        {
            return kGlyphs[i].rows;
        }
    }
    return nullptr;
}

// 从 UTF-8 解一个码点；非法字节返回 U+FFFD 并前移 1 字节
static unsigned int nextCodepoint(const unsigned char*& p)
{
    const unsigned char c = *p;
    if (c < 0x80)
    {
        ++p;
        return (unsigned int)c;
    }
    int extra = 0;
    unsigned int cp = 0;
    if ((c & 0xE0) == 0xC0) { extra = 1; cp = c & 0x1F; }
    else if ((c & 0xF0) == 0xE0) { extra = 2; cp = c & 0x0F; }
    else if ((c & 0xF8) == 0xF0) { extra = 3; cp = c & 0x07; }
    else { ++p; return 0xFFFDu; }
    for (int i = 1; i <= extra; ++i)
    {
        if ((p[i] & 0xC0) != 0x80)
        {
            p += i;
            return 0xFFFDu;
        }
        cp = (cp << 6) | (p[i] & 0x3F);
    }
    p += extra + 1;
    return cp;
}

// 画一串码点对应的中文（调用前已确认所有字形存在）；fontPx = 单字像素高度
static void drawCodepoints(image_buffer_t* img, const unsigned int* cps, int n, int x, int y, int fontPx)
{
    if (img == nullptr || cps == nullptr || n <= 0)
    {
        return;
    }
    if (fontPx < 1)
    {
        fontPx = 1;
    }

    const int step = fontPx;
    const int tagW = step * n;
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
    if (y + tagH + 4 > img->height)
    {
        y = img->height - tagH - 4;
    }
    if (y < 0)
    {
        y = 0;
    }

    fillRect(img, x - 2, y - 2, tagW + 4, tagH + 4, 0x00FFFFFFu);
    for (int i = 0; i < n; ++i)
    {
        drawGlyph(img, findGlyph(cps[i]), x + i * step, y, fontPx, 0x00FF0000u);
    }
}

/*
    在 (x, y) 处画配置的中文标注：白底 + 红字；fontPx = 单字像素高度。
    返回 true 表示按给定文字画出；false 表示文字为空或含未内置字形，已改用“有缺陷”。
*/
static bool drawTextTag(image_buffer_t* img, const char* utf8, int x, int y, int fontPx)
{
    unsigned int cps[64];
    int n = 0;
    bool ok = (utf8 != nullptr && utf8[0] != '\0');
    if (ok)
    {
        const unsigned char* p = (const unsigned char*)utf8;
        while (*p != '\0' && n < 64)
        {
            const unsigned int cp = nextCodepoint(p);
            if (findGlyph(cp) == nullptr)
            {
                ok = false;
                break;
            }
            cps[n++] = cp;
        }
        if (ok && *p != '\0')
        {
            ok = false;
        }
    }
    if (ok && n > 0)
    {
        drawCodepoints(img, cps, n, x, y, fontPx);
        return true;
    }

    // 兜底：原来的固定“有缺陷”
    static const unsigned int kFallback[3] = { 0x6709u, 0x7F3Au, 0x9677u };
    drawCodepoints(img, kFallback, 3, x, y, fontPx);
    return false;
}

// 兼容旧调用：固定画“有缺陷”；fontPx = 单字像素高度
static void drawDefectTag(image_buffer_t* img, int x, int y, int fontPx)
{
    static const unsigned int kTag[3] = { 0x6709u, 0x7F3Au, 0x9677u };
    drawCodepoints(img, kTag, 3, x, y, fontPx);
}

} // namespace defect_label

#endif // RKNN_YOLOV8_DEFECT_LABEL_H
