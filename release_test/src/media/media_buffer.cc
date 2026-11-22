#include "media_buffer.h"

#include <deque>
#include <mutex>
#include <thread>
#include <cassert>
#include <condition_variable>

class MediaBuffer
{
public:
    MediaBuffer() {}
    ~MediaBuffer();

    // --------- 存放 rgb 数据格式的缓冲区 ---------
    void push_rgb_media(cv::Mat img, int id)
    {
        if (img.rows == 0 || img.cols == 0)
        {
            return;
        }
        {
            std::lock_guard<std::mutex> lock(mutex1_);
            rgb_buffer_.push_back(img);
        }
    }

    cv::Mat pop_rgb_media()
    {
        while (rgb_buffer_.empty())
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        std::unique_lock<std::mutex> lock(mutex1_);
        cv::Mat img = rgb_buffer_.back();
        rgb_buffer_.pop_back();
        return img;
    }

private:
    int buffer_limit_ = 15;
    std::mutex mutex1_;
    std::deque<cv::Mat> rgb_buffer_;
};

static MediaBuffer *g_media_buffer = nullptr;

void init_media_buffer()
{
    g_media_buffer = new MediaBuffer();
}

void push_rgb_media(cv::Mat img, int id)
{
    while (g_media_buffer == nullptr)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1000));
    }
    g_media_buffer->push_rgb_media(img, id);
}

cv::Mat pop_rgb_media()
{
    while (g_media_buffer == nullptr)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1000));
    }
    return g_media_buffer->pop_rgb_media();
}
