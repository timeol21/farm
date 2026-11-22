#include <random>
#include "crnn_rec.h"
#include "utils/logging.h"
#include <chrono>
#include <iostream>
#include <sstream>

CRNNRec::CRNNRec()
{
    rknn_engine_ = CreateRKNNEngine();
    input_tensor_.data = nullptr;
    want_float_ = false;
}

CRNNRec::~CRNNRec()
{
    // release input tensor and output tensor
    NN_LOG_DEBUG("release input tensor");
    if (input_tensor_ .data!= nullptr)
    {
        free(input_tensor_.data);
        input_tensor_.data = nullptr;
    }
    NN_LOG_DEBUG("release output tensor");
    for (auto &tensor : output_tensors_)
    {
        if (tensor.data != nullptr)
        {
            free(tensor.data);
            tensor.data = nullptr;
        }
    }    
}


std::string process_plate_text(float* output, int time_steps, int num_classes) 
{
    /**
     * 处理车牌字符识别结果
     * @param output CRNN模型的输出指针，形状为(1,21,78)
     * @param time_steps 时间步数(21)
     * @param num_classes 字符类别数(78)
     * @return 识别出的车牌字符串
     */
    
     std::vector<int> max_index;
     for (int t = 0; t < time_steps; ++t) 
     {
         float* timestep_data = output + t * num_classes;
         int max_idx = 0;
         float max_val = timestep_data[0];
         
         // 找到当前时间步的最大值索引
         for (int c = 1; c < num_classes; ++c) 
         {
             if (timestep_data[c] > max_val) 
             {
                 max_val = timestep_data[c];
                 max_idx = c;
             }
         }
         max_index.push_back(max_idx);
     }
     
     // 解码车牌
     std::string plate_text;
     int prev_char_idx = -1;
     for (int idx : max_index) 
     {
         // 跳过空白字符和重复字符
         if (plate_chr[idx] != "#" && idx != prev_char_idx) 
         {
             plate_text += plate_chr[idx];
         }
         prev_char_idx = idx;
     }
     
     return plate_text;
}

std::string process_plate_color(float* output, int num_colors) 
{
    /**
     * 处理车牌颜色分类结果
     * @param output 颜色分类输出指针，形状为(1,5)
     * @param num_colors 颜色类别数(5)
     * @return 识别出的颜色字符串
     */
    
    int max_idx = 0;
    float max_val = output[0];
    
    // 找到最大概率的颜色索引
    for (int i = 1; i < num_colors; ++i) 
    {
        if (output[i] > max_val) 
        {
            max_val = output[i];
            max_idx = i;
        }
    }
    
    return plate_color_list[max_idx];
}


int32_t CRNNRec::LoadModel(const char* model_file_path)
{
    auto ret = rknn_engine_->LoadModelFile(model_file_path);
    if (ret != 0)
    {
        NN_LOG_ERROR("yolov8 load model file failed");
        return ret;
    }
    
    auto input_attrs = rknn_engine_->GetInputAttrs();
    if (input_attrs.size() != 1)
    {
        NN_LOG_ERROR("yolov8 input tensor number is not 1, but %ld", input_attrs.size());
        return -1;
    }

    input_tensor_.attr.n_dims = input_attrs[0].n_dims;
    input_tensor_.attr.index = 0;
    input_tensor_.attr.type = RKNN_TENSOR_UINT8;
    input_tensor_.attr.fmt = RKNN_TENSOR_NHWC;
    if (input_attrs[0].fmt == RKNN_TENSOR_NCHW)
    {
        input_tensor_.attr.dims[0] = input_attrs[0].dims[0];
        input_tensor_.attr.dims[1] = input_attrs[0].dims[2];
        input_tensor_.attr.dims[2] = input_attrs[0].dims[3];
        input_tensor_.attr.dims[3] = input_attrs[0].dims[1];
    }
    else if (input_attrs[0].fmt == RKNN_TENSOR_NHWC)
    {
        input_tensor_.attr.dims[0] = input_attrs[0].dims[0];
        input_tensor_.attr.dims[1] = input_attrs[0].dims[1];
        input_tensor_.attr.dims[2] = input_attrs[0].dims[2];
        input_tensor_.attr.dims[3] = input_attrs[0].dims[3];
    }
    else
    {
        NN_LOG_ERROR("unsupported input layout");
        exit(-1);
    }
    
    input_tensor_.attr.n_elems = input_attrs[0].dims[0] * input_attrs[0].dims[1] * 
                                 input_attrs[0].dims[2] * input_attrs[0].dims[3];

    input_tensor_.attr.size = input_tensor_.attr.n_elems * sizeof(uint8_t);
    input_tensor_.data = malloc(input_tensor_.attr.size);

    auto output_attrs = rknn_engine_->GetOuputAttrs();
    if (output_attrs[0].type == RKNN_TENSOR_FLOAT16)
    {
        want_float_ = true;
        NN_LOG_WARNING("yolov8 output tensor type is float16, want type set to float32");
    }

    for (uint32_t i = 0; i < output_attrs.size(); i++)
    {
        rknn_tensor_data_c tensor;

        tensor.attr.n_elems = output_attrs[i].n_elems;
        tensor.attr.n_dims = output_attrs[i].n_dims;
        for (uint32_t j = 0; j < output_attrs[i].n_dims; j++)
        {
            tensor.attr.dims[j] = output_attrs[i].dims[j];
        }
        // output tensor needs to be float32
        tensor.attr.type = want_float_ ? RKNN_TENSOR_FLOAT16 : output_attrs[i].type;
        tensor.attr.index = 0;
        tensor.attr.size = output_attrs[i].n_elems * sizeof(get_type_string(tensor.attr.type));
        tensor.data = malloc(tensor.attr.size);
        output_tensors_.push_back(tensor);
        out_zps_.push_back(output_attrs[i].zp);
        out_scales_.push_back(output_attrs[i].scale);  
    }
    
    return 0;
}

int32_t CRNNRec::Preprocess(const cv::Mat &img, const std::string process_type, cv::Mat &image_letterbox)
{
    cv::resize(img, image_letterbox, cv::Size(168, 48));
    cv::cvtColor(image_letterbox, image_letterbox, cv::COLOR_RGB2BGR);
    cvimg2tensor(image_letterbox, input_tensor_.attr.dims[2], input_tensor_.attr.dims[1], input_tensor_);
    return 0;
}

int32_t CRNNRec::Inference()
{
    std::vector<rknn_tensor_data_c> inputs;
    inputs.push_back(input_tensor_);
    return rknn_engine_->Inference(inputs, output_tensors_, want_float_);
}



int32_t CRNNRec::Postprocess(const cv::Mat &img, crnnnet_result &rcnn_rec_result) 
{
    void *output_data[output_tensors_.size()];
    for (uint32_t i = 0; i < output_tensors_.size(); i++)
    {
        output_data[i] = (void *)output_tensors_[i].data;
    }

    // 识别模型输出是 int8，需要反量化 (qnt - zp) * scale 得到 float
    // output[0] = 车牌字符 (1,21,78), output[1] = 颜色 (1,5)
    int n_chars = output_tensors_[0].attr.n_elems;   // 21*78 = 1638
    int n_color = output_tensors_[1].attr.n_elems;   // 5

    std::vector<float> text_buf(n_chars);
    std::vector<float> color_buf(n_color);

    if (!want_float_)
    {
        int8_t* qnt_text = static_cast<int8_t*>(output_data[0]);
        int8_t* qnt_color = static_cast<int8_t*>(output_data[1]);
        int zp_text = out_zps_[0];
        float scale_text = out_scales_[0];
        int zp_color = out_zps_[1];
        float scale_color = out_scales_[1];
        for (int i = 0; i < n_chars; i++)
            text_buf[i] = ((float)qnt_text[i] - (float)zp_text) * scale_text;
        for (int i = 0; i < n_color; i++)
            color_buf[i] = ((float)qnt_color[i] - (float)zp_color) * scale_color;
    }
    else
    {
        float* ftext = static_cast<float*>(output_data[0]);
        float* fcolor = static_cast<float*>(output_data[1]);
        for (int i = 0; i < n_chars; i++)
            text_buf[i] = ftext[i];
        for (int i = 0; i < n_color; i++)
            color_buf[i] = fcolor[i];
    }

    // 处理车牌文本
    std::string plate_text = process_plate_text(text_buf.data(), 21, 78);
    
    // 处理车牌颜色
    std::string plate_color = process_plate_color(color_buf.data(), 5);
    
    // 将结果存入rcnn_rec_result
    rcnn_rec_result.plate_name = plate_text;
    rcnn_rec_result.plate_color = plate_color;

    return 0;
}


int32_t CRNNRec::Run(const cv::Mat &img, crnnnet_result &lpr_rec_result)
{
    // auto start = std::chrono::steady_clock::now();
    cv::Mat image_letterbox;
    Preprocess(img, "opencv", image_letterbox);
    // cv::imwrite("./image_letterbox.jpg", image_letterbox);
    // auto preprocess_end = std::chrono::steady_clock::now();

    Inference();
    // auto inference_end = std::chrono::steady_clock::now();
    Postprocess(image_letterbox, lpr_rec_result);
    // auto postprocess_end = std::chrono::steady_clock::now();
    // auto preprocess_time = std::chrono::duration_cast<std::chrono::milliseconds>(preprocess_end - start).count();
    // auto inference_time = std::chrono::duration_cast<std::chrono::milliseconds>(inference_end - preprocess_end).count();
    // auto postprocess_time = std::chrono::duration_cast<std::chrono::milliseconds>(postprocess_end - inference_end).count();
    // std::ostringstream log;
    // log << "Preprocess time: " << preprocess_time << " ms, "
    //     << "Inference time: " << inference_time << " ms, "
    //     << "Postprocess time: " << postprocess_time << " ms" << "\n";
    
    // std::cout << log.str();

    return 0;    
}

