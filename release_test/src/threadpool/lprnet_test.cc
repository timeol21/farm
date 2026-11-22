#include <random>
#include "lprnet_test.h"
#include "utils/logging.h"
#include <chrono>
#include <iostream>
#include <sstream>

LPRNet::LPRNet()
{
    rknn_engine_ = CreateRKNNEngine();
    input_tensor_.data = nullptr;
    want_float_ = false;
}

LPRNet::~LPRNet()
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

int32_t LPRNet::LoadModel(const char* model_file_path)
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

int LPRNet::Preprocess(const cv::Mat &img, const std::string process_type, cv::Mat &image_letterbox)
{
    cv::resize(img, image_letterbox, cv::Size(94, 24));
    cv::cvtColor(image_letterbox, image_letterbox, cv::COLOR_RGB2BGR);
    cvimg2tensor(image_letterbox, input_tensor_.attr.dims[2], input_tensor_.attr.dims[1], input_tensor_);
    return 0;
}

int LPRNet::Inference()
{
    std::vector<rknn_tensor_data_c> inputs;
    inputs.push_back(input_tensor_);
    return rknn_engine_->Inference(inputs, output_tensors_, want_float_);
}

int LPRNet::Postprocess(const cv::Mat &img, lprnet_result &lpr_rec_result) {
    // 1. 提取推理结果
    void *output_data = output_tensors_[0].data; // 假设 outputs[0] 是推理结果

    // Post Process
    int OUT_COLS = 18;
    int OUT_ROWS = 68;

    std::vector<int> no_repeat_blank_label{};
    float prebs[OUT_COLS];
    int pre_c;
    for (int x = 0; x < OUT_COLS; x++) // Traverse OUT_COLS license plate positions
    {
        float *ptr = (float *)output_data;
        float preb[OUT_ROWS];
        for (int y = 0; y < OUT_ROWS; y++) // Traverse OUT_ROWS string positions
        {
            preb[y] = ptr[x];
            ptr += OUT_COLS;
        }
        int max_num_index = std::max_element(preb, preb + OUT_ROWS) - preb;
        prebs[x] = max_num_index;
    }

    // Remove duplicates and blanks
    pre_c = prebs[0];
    if (pre_c != OUT_ROWS - 1)
    {
        no_repeat_blank_label.push_back(pre_c);
    }
    for (int value : prebs)
    {
        if (value == OUT_ROWS - 1 or value == pre_c)
        {
            continue;
        }
        no_repeat_blank_label.push_back(value);
        pre_c = value;
    }

    // The license plate is converted into a string according to the dictionary
    lpr_rec_result.plate_name.clear();
    for (int hh : no_repeat_blank_label)
    {
        lpr_rec_result.plate_name += plate_code[hh];
    }    

    return 0; // 成功返回
}

// void letterbox_decode(std::vector<Detection> &objects, bool hor, int pad)
// {
//     for (auto &obj : objects)
//     {
//         if (hor)
//         {
//             obj.box.x -= pad;
//         }
//         else
//         {
//             obj.box.y -= pad;
//         }
//     }
// }


int LPRNet::Run(const cv::Mat &img, lprnet_result &lpr_rec_result)
{
    auto start = std::chrono::steady_clock::now();
    cv::imwrite("./ori.jpg", img);
    cv::Mat image_letterbox;
    Preprocess(img, "opencv", image_letterbox);
    std::cout << "---------------- 3 -----------------" << std::endl;
    cv::imwrite("./image_letterbox.jpg", image_letterbox);
    auto preprocess_end = std::chrono::steady_clock::now();

    Inference();
    auto inference_end = std::chrono::steady_clock::now();
    std::cout << "---------------- 4 -----------------" << std::endl;
    Postprocess(image_letterbox, lpr_rec_result);
    auto postprocess_end = std::chrono::steady_clock::now();
    std::cout << "---------------- 5 -----------------" << std::endl;
    // letterbox_decode(objects, letter_box_info_.hor, letter_box_info_.pad);
    auto preprocess_time = std::chrono::duration_cast<std::chrono::milliseconds>(preprocess_end - start).count();
    auto inference_time = std::chrono::duration_cast<std::chrono::milliseconds>(inference_end - preprocess_end).count();
    auto postprocess_time = std::chrono::duration_cast<std::chrono::milliseconds>(postprocess_end - inference_end).count();
    std::ostringstream log;
    log << "Preprocess time: " << preprocess_time << " ms, "
        << "Inference time: " << inference_time << " ms, "
        << "Postprocess time: " << postprocess_time << " ms" << "\n";
    
    std::cout << log.str();

    return 0;    
}

