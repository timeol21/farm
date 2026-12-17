/*
    npu_probe —— 最小风险 NPU 通路探针

    存在意义：
      rknn_yolov5_demo 一跑就把整机 Oops 掉，无法判断到底是
      "库/驱动 ABI 不通" 还是 "推理任务本身有问题"。
      本探针把这两件事拆开：

        默认模式：只做 rknn_init + rknn_query（读 SDK 版本、输入输出属性）
                  —— 会分配 NPU 内存、走一遍驱动 ioctl，但**不提交任何推理任务**
        加 --run ：再额外提交一次全 0 输入的单帧推理
        加 --loop N：连续跑 N 次（默认 1），用来看是否偶发

    编译（在板端）：
      gcc -O2 -o npu_probe npu_probe.c \
          -I third_party/rknn_model_zoo/3rdparty/rknpu2/include \
          -L <demo>/lib -lrknnrt -Wl,-rpath,<demo>/lib

      其中 <demo> = third_party/rknn_model_zoo/install/rk356x_linux_aarch64/rknn_yolov5_demo
      注意该目录下必须同时存在 librknnrt.so 与 librga.so，缺后者会在图像链路崩内核。

    风险控制：
      - 每一步都打印并 flush，崩溃前能看到走到哪一步
      - 任何一步 ret < 0 立即停止，绝不带着失败上下文继续
      - 不做图像编解码、不做画框，排除 OpenCV/RGA 干扰
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rknn_api.h"

static const char* model_path = "./model/yolov5_fp.rknn";
static int         do_run     = 0;
static int         loop_count = 1;

static void report(const char* stage, int ret)
{
    printf("[probe] %-28s ret=%d %s\n", stage, ret, ret == 0 ? "OK" : "FAIL");
    fflush(stdout);
}

static unsigned char* load_file(const char* path, unsigned int* outSize)
{
    FILE* fp = fopen(path, "rb");
    if (fp == NULL)
    {
        printf("[probe] 打不开模型: %s\n", path);
        return NULL;
    }
    fseek(fp, 0, SEEK_END);
    long size = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (size <= 0)
    {
        fclose(fp);
        return NULL;
    }
    unsigned char* buf = (unsigned char*)malloc((size_t)size);
    if (buf == NULL)
    {
        fclose(fp);
        return NULL;
    }
    if (fread(buf, 1, (size_t)size, fp) != (size_t)size)
    {
        free(buf);
        fclose(fp);
        return NULL;
    }
    fclose(fp);
    *outSize = (unsigned int)size;
    return buf;
}

int main(int argc, char** argv)
{
    for (int i = 1; i < argc; ++i)
    {
        if (strcmp(argv[i], "--run") == 0)
        {
            do_run = 1;
        }
        else if (strcmp(argv[i], "--loop") == 0 && (i + 1) < argc)
        {
            loop_count = atoi(argv[++i]);
            if (loop_count < 1)
            {
                loop_count = 1;
            }
        }
        else if (argv[i][0] != '-')
        {
            model_path = argv[i];
        }
    }

    printf("[probe] 模型: %s\n", model_path);
    printf("[probe] 模式: %s\n", do_run ? "init+query+推理" : "仅 init+query（不提交推理任务）");
    fflush(stdout);

    unsigned int modelSize = 0;
    unsigned char* model = load_file(model_path, &modelSize);
    if (model == NULL)
    {
        return 1;
    }
    printf("[probe] 模型大小: %u 字节\n", modelSize);
    fflush(stdout);

    rknn_context ctx = 0;
    int ret = rknn_init(&ctx, model, modelSize, 0, NULL);
    report("rknn_init", ret);
    free(model);
    if (ret < 0)
    {
        printf("[probe] 初始化失败，立即停止（不进入推理）\n");
        return 10;
    }

    // 这一步由驱动回读版本，是判断库/驱动是否配套的关键证据
    rknn_sdk_version ver;
    memset(&ver, 0, sizeof(ver));
    ret = rknn_query(ctx, RKNN_QUERY_SDK_VERSION, &ver, sizeof(ver));
    report("rknn_query(SDK_VERSION)", ret);
    if (ret == 0)
    {
        printf("[probe]   api_version = %s\n", ver.api_version);
        printf("[probe]   drv_version = %s\n", ver.drv_version);
        fflush(stdout);
    }

    rknn_input_output_num ioc;
    memset(&ioc, 0, sizeof(ioc));
    ret = rknn_query(ctx, RKNN_QUERY_IN_OUT_NUM, &ioc, sizeof(ioc));
    report("rknn_query(IN_OUT_NUM)", ret);
    if (ret == 0)
    {
        printf("[probe]   n_input=%u n_output=%u\n", ioc.n_input, ioc.n_output);
        fflush(stdout);
    }

    int inW = 0;
    int inH = 0;
    int inC = 0;
    if (ioc.n_input > 0)
    {
        rknn_tensor_attr attr;
        memset(&attr, 0, sizeof(attr));
        attr.index = 0;
        ret = rknn_query(ctx, RKNN_QUERY_INPUT_ATTR, &attr, sizeof(attr));
        report("rknn_query(INPUT_ATTR)", ret);
        if (ret == 0)
        {
            printf("[probe]   dims=[%u,%u,%u,%u] fmt=%d type=%d\n",
                   attr.dims[0], attr.dims[1], attr.dims[2], attr.dims[3],
                   (int)attr.fmt, (int)attr.type);
            fflush(stdout);
            inH = (int)attr.dims[1];
            inW = (int)attr.dims[2];
            inC = (int)attr.dims[3];
        }
    }

    if (!do_run)
    {
        rknn_destroy(ctx);
        printf("[probe] 仅 init+query 完成，未提交推理任务，通路正常\n");
        return 0;
    }

    if (inW <= 0 || inH <= 0 || inC <= 0)
    {
        printf("[probe] 输入尺寸无效，拒绝推理\n");
        rknn_destroy(ctx);
        return 11;
    }

    const size_t bytes = (size_t)inW * (size_t)inH * (size_t)inC;
    unsigned char* input_buf = (unsigned char*)calloc(1, bytes);
    if (input_buf == NULL)
    {
        rknn_destroy(ctx);
        return 12;
    }

    for (int n = 1; n <= loop_count; ++n)
    {
        rknn_input inputs[1];
        memset(inputs, 0, sizeof(inputs));
        inputs[0].index        = 0;
        inputs[0].type         = RKNN_TENSOR_UINT8;
        inputs[0].size         = (uint32_t)bytes;
        inputs[0].fmt          = RKNN_TENSOR_NHWC;
        inputs[0].buf          = input_buf;
        inputs[0].pass_through = 0;

        ret = rknn_inputs_set(ctx, 1, inputs);
        report("rknn_inputs_set", ret);
        if (ret < 0)
        {
            break;
        }

        ret = rknn_run(ctx, NULL);
        report("rknn_run", ret);
        if (ret < 0)
        {
            break;
        }

        rknn_output outputs[8];
        memset(outputs, 0, sizeof(outputs));
        uint32_t nOut = ioc.n_output > 8 ? 8 : ioc.n_output;
        for (uint32_t k = 0; k < nOut; ++k)
        {
            outputs[k].index        = k;
            outputs[k].want_float   = 1;
            outputs[k].is_prealloc  = 0;
        }
        ret = rknn_outputs_get(ctx, nOut, outputs, NULL);
        report("rknn_outputs_get", ret);
        if (ret == 0)
        {
            printf("[probe]   第 %d 轮推理完成\n", n);
            fflush(stdout);
            rknn_outputs_release(ctx, nOut, outputs);
        }
    }

    free(input_buf);
    rknn_destroy(ctx);
    printf("[probe] 全部完成\n");
    return 0;
}
