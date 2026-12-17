// 验证 CSDN 文章D 的核心技术点：RGA 硬件做 NV16 → NV12 色彩转换（imcvtcolor）。
//
// 输入：NV16 裸帧（YUV422SP，w*h*2 字节）
// 输出：NV12 裸帧（YUV420SP，w*h*3/2 字节）
//
// 编译： g++ -O2 -o build/rga_convert src/rga_convert.cpp -I/usr/include/rga -lrga
#include <cstddef>          // 必须先于 rga 头文件：im2d_task.h 里用了 NULL
#include <rga/im2d.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

int main(int argc, char **argv)
{
	const int w = (argc > 1) ? std::atoi(argv[1]) : 1280;
	const int h = (argc > 2) ? std::atoi(argv[2]) : 720;
	const char *in = (argc > 3) ? argv[3] : "/tmp/nv16.raw";
	const char *out = (argc > 4) ? argv[4] : "/tmp/nv12.raw";

	const size_t nv16 = static_cast<size_t>(w) * h * 2;
	const size_t nv12 = static_cast<size_t>(w) * h * 3 / 2;

	std::vector<unsigned char> src(nv16, 0x80);
	std::vector<unsigned char> dst(nv12, 0x00);

	FILE *fp = std::fopen(in, "rb");
	if (fp)
	{
		const size_t got = std::fread(src.data(), 1, nv16, fp);
		std::fclose(fp);
		std::printf("输入 %s：读到 %zu 字节（需要 %zu）\n", in, got, nv16);
		if (got < nv16)
		{
			std::printf("[警告] 输入不足，尾部补 0x80\n");
		}
	}
	else
	{
		std::printf("[警告] 打不开 %s，改用合成渐变数据测吞吐\n", in);
		for (int y = 0; y < h; y++)
		{
			for (int x = 0; x < w; x++)
			{
				src[y * w + x] = static_cast<unsigned char>((x * 255) / (w - 1));
			}
		}
	}

	rga_buffer_t sbuf = wrapbuffer_virtualaddr(src.data(), w, h, RK_FORMAT_YCbCr_422_SP);
	rga_buffer_t dbuf = wrapbuffer_virtualaddr(dst.data(), w, h, RK_FORMAT_YCbCr_420_SP);

	IM_STATUS st = imcvtcolor(sbuf, dbuf, RK_FORMAT_YCbCr_422_SP, RK_FORMAT_YCbCr_420_SP);
	if (st != IM_STATUS_SUCCESS)
	{
		std::printf("[不成立] imcvtcolor 失败：%s\n", imStrError(st));
		return 4;
	}
	std::printf("imcvtcolor 成功（NV16 → NV12，%dx%d）\n", w, h);

	const int loops = 30;
	const auto t0 = std::chrono::steady_clock::now();
	for (int i = 0; i < loops; i++)
	{
		imcvtcolor(sbuf, dbuf, RK_FORMAT_YCbCr_422_SP, RK_FORMAT_YCbCr_420_SP);
	}
	const auto t1 = std::chrono::steady_clock::now();
	const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count() / loops;
	std::printf("RGA 转换 %d 次，平均 %.2f ms/帧（1280×720 理论上限约 33 ms/帧@30fps）\n", loops, ms);

	FILE *fo = std::fopen(out, "wb");
	if (fo)
	{
		std::fwrite(dst.data(), 1, nv12, fo);
		std::fclose(fo);
		std::printf("输出 %s：%zu 字节\n", out, nv12);
	}
	return 0;
}
