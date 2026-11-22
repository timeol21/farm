
#include "rknn_api.h"
#include <vector>
#include <iostream>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <opencv2/opencv.hpp>
static void print_tensor_attr(rknn_tensor_attr *attr)
{
    printf("  index=%d, name=%s, n_dims=%d, dims=[%d, %d, %d, %d], n_elems=%d, size=%d, fmt=%s, type=%s, qnt_type=%s, "
                "zp=%d, scale=%f",
                attr->index, attr->name, attr->n_dims, attr->dims[0], attr->dims[1], attr->dims[2], attr->dims[3],
                attr->n_elems, attr->size, get_format_string(attr->fmt), get_type_string(attr->type),
                get_qnt_type_string(attr->qnt_type), attr->zp, attr->scale);
}

// -------------------------- 用于加载模型成二进制文件的函数 ----------------------------------
static unsigned char *load_model(const char *filename, int *model_size)
{
    FILE *fp = fopen(filename, "rb");
    if (fp == nullptr)
    {
        printf("fopen %s fail!", filename);
        return nullptr;
    }
    fseek(fp, 0, SEEK_END);
    int model_len = ftell(fp);
    unsigned char *model = (unsigned char *)malloc(model_len);
    fseek(fp, 0, SEEK_SET);
    if (model_len != fread(model, 1, model_len, fp))
    {
        printf("fread %s fail!", filename);
        free(model);
        return nullptr;
    }
    *model_size = model_len;
    if (fp)
    {
        fclose(fp);
    }
    return model;
}

// -------------------- softmax函数 --------------------
std::vector<float> softmax(const std::vector<float>& scores) 
{
    float max_score = *std::max_element(scores.begin(), scores.end());
    std::vector<float> exp_scores(scores.size());
    float sum_exp_scores = 0;

    for (size_t i = 0; i < scores.size(); ++i) {
        exp_scores[i] = std::exp(scores[i] - max_score);
        sum_exp_scores += exp_scores[i];
    }

    std::vector<float> probabilities(scores.size());
    for (size_t i = 0; i < scores.size(); ++i) {
        probabilities[i] = exp_scores[i] / sum_exp_scores;
    }
    return probabilities;
}

int main()
{
    std::string model_file = "./weights/yolov8n_license_plate_detect_relu_float.rknn";
    // 加载模型文件
    int model_len = 0;                                          // 模型文件大小
    auto model = load_model(model_file.c_str(), &model_len);    // 加载模型文件
    if (model == nullptr)
    {
        printf("load model file %s fail!", model_file);
        return -1;                                              // 返回错误码：加载模型文件失败
    }

    // 创建rknn_context对象
    rknn_context rknn_ctx_;
    int ret = rknn_init(&rknn_ctx_, model, model_len, 0, NULL);

    // -------------------------- 常用查询代码 ----------------------------------
    // 1.查询版本信息
    rknn_sdk_version version;
    ret = rknn_query(rknn_ctx_, RKNN_QUERY_SDK_VERSION, &version, sizeof(rknn_sdk_version));
    if (ret < 0)
    {
        printf("rknn_init error ret=%d\n", ret);
        return -1;
    }
    printf("sdk version: %s driver version: %s\n", version.api_version, version.drv_version);

    // 2.查询rknn输入输出个数
    rknn_input_output_num io_num;
    ret = rknn_query(rknn_ctx_, RKNN_QUERY_IN_OUT_NUM, &io_num, sizeof(io_num));
    if (ret < 0)
    {
        printf("rknn_init error ret=%d\n", ret);
        return -1;
    }
    printf("model input num: %d, output num: %d\n", io_num.n_input, io_num.n_output);

    // 3.查询rknn输入属性
    rknn_tensor_attr input_attrs[io_num.n_input];
    memset(input_attrs, 0, sizeof(input_attrs));
    for (int i = 0; i < io_num.n_input; i++)
    {
        input_attrs[i].index = i;
        ret = rknn_query(rknn_ctx_, RKNN_QUERY_INPUT_ATTR, &(input_attrs[i]), sizeof(rknn_tensor_attr));
        if (ret < 0)
        {
            printf("rknn_init error ret=%d\n", ret);
            return -1;
        }
        print_tensor_attr(&(input_attrs[i]));        // 打印属性函数，rk代码中有给出
    }

    // 4.查询输出属性
    rknn_tensor_attr output_attrs[io_num.n_output];
    memset(output_attrs, 0, sizeof(output_attrs));
    for (int i = 0; i < io_num.n_output; i++)
    {
        output_attrs[i].index = i;
        ret = rknn_query(rknn_ctx_, RKNN_QUERY_OUTPUT_ATTR, &(output_attrs[i]), sizeof(rknn_tensor_attr));
        if (ret < 0)
        {
            printf("rknn_init error ret=%d\n", ret);
            return -1;
        }
        print_tensor_attr(&(output_attrs[i]));
    }

    // --------------------- 创建RKNN Input数据前，需要先设置一下输入相关信息 ---------------------
    int channel = 3;
    int width = 0;
    int height = 0;
    // 根据query接口得到的input_attrs的输出格式，设置channel，height，width
    if (input_attrs[0].fmt == RKNN_TENSOR_NCHW)
    {
        printf("model is NCHW input fmt\n");
        channel = input_attrs[0].dims[1];
        height = input_attrs[0].dims[2];
        width = input_attrs[0].dims[3];
    }
    else
    {
        printf("model is NHWC input fmt\n");
        height = input_attrs[0].dims[1];
        width = input_attrs[0].dims[2];
        channel = input_attrs[0].dims[3];
    }

    cv::Mat image = cv::imread("./img/3.jpg");                        // 输入示例

    // --------------------- 创建rknn_input对象 --------------------- 
    rknn_input inputs[1];
    memset(inputs, 0, sizeof(inputs));
    inputs[0].index = 0;
    inputs[0].type = RKNN_TENSOR_FLOAT32;                             // 重点，此处需要设置输入数据的类型
    inputs[0].size = image.total() * image.elemSize();                // 重点，此处需要设置输入数据的大小，除上述方法外，还可使用：heght * width * channl * sizeof(type) 的方式来计算
    inputs[0].fmt = RKNN_TENSOR_NHWC;
    inputs[0].pass_through = false; 
    inputs[0].buf = image.data;                                       // 重点，此处需要设置inputs的数据，如果是用opencv读取的图片，就是image.data, 如果用其他方式读取图片，image.data换成对应的数据/数据地址即可
    int ret = rknn_inputs_set(rknn_ctx_, 1, inputs);

    ret = rknn_run(rknn_ctx_, nullptr);


    rknn_output rknn_outputs[9];
    ret = rknn_outputs_get(rknn_ctx_, 9, rknn_outputs, NULL);
    for (int i = 0; i < io_num.n_output; i++)
    {
        rknn_outputs[i].index = i;
        rknn_outputs[i].want_float = true;                             // 将结果转化为float类型
    }
}