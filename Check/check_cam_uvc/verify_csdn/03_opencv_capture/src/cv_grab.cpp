// 验证 CSDN 文章C（RK3588实战：Qt+OpenCV 环境搭建与 USB 摄像头实时采集）
// 里唯一与 UVC 相关的那一步：OpenCV 的 VideoCapture 能不能打开 UVC 并协商 MJPG。
// Qt 部分按需求不验证（不属于 UVC 链路）。
//
// 编译： g++ -O2 -o build/cv_grab src/cv_grab.cpp $(pkg-config --cflags --libs opencv4)
#include <opencv2/opencv.hpp>

#include <chrono>
#include <cstdio>
#include <string>

int main(int argc, char **argv)
{
	const std::string dev = (argc > 1) ? argv[1] : "/dev/video0";
	const std::string out = (argc > 2) ? argv[2] : "/tmp/cv_grab.jpg";

	cv::VideoCapture cap(dev, cv::CAP_V4L2);
	if (!cap.isOpened())
	{
		std::printf("[不成立] VideoCapture 打不开 %s\n", dev.c_str());
		return 4;
	}

	// 代码与文章一致：先设 fourcc 再设分辨率（顺序会影响协商结果）
	cap.set(cv::CAP_PROP_FOURCC, cv::VideoWriter::fourcc('M', 'J', 'P', 'G'));
	cap.set(cv::CAP_PROP_FRAME_WIDTH, 1280);
	cap.set(cv::CAP_PROP_FRAME_HEIGHT, 720);
	cap.set(cv::CAP_PROP_FPS, 30);

	const double w = cap.get(cv::CAP_PROP_FRAME_WIDTH);
	const double h = cap.get(cv::CAP_PROP_FRAME_HEIGHT);
	const int fourcc = static_cast<int>(cap.get(cv::CAP_PROP_FOURCC));
	char fcc[5] = {static_cast<char>(fourcc & 0xFF), static_cast<char>((fourcc >> 8) & 0xFF),
	               static_cast<char>((fourcc >> 16) & 0xFF), static_cast<char>((fourcc >> 24) & 0xFF), 0};
	std::printf("协商结果：%.0fx%.0f  fourcc=%s  fps=%.0f\n", w, h, fcc, cap.get(cv::CAP_PROP_FPS));

	// OpenCV 4.2 起默认走 V4L2 后端；文章未提但必须丢帧，否则前几帧是未收敛的
	cv::Mat frame;
	for (int i = 0; i < 10; i++)
	{
		cap.grab();
	}

	const auto t0 = std::chrono::steady_clock::now();
	int n = 0;
	for (int i = 0; i < 30; i++)
	{
		if (!cap.read(frame) || frame.empty())
		{
			break;
		}
		n++;
	}
	const auto t1 = std::chrono::steady_clock::now();
	cap.release();

	if (n == 0)
	{
		std::printf("[不成立] read() 未取到帧\n");
		return 5;
	}

	const double sec = std::chrono::duration<double>(t1 - t0).count();
	std::printf("读 %d 帧耗时 %.3f s → %.1f fps；帧尺寸 %dx%d\n", n, sec, n / sec, frame.cols, frame.rows);

	cv::imwrite(out, frame);
	std::printf("留图：%s\n", out.c_str());
	return 0;
}
