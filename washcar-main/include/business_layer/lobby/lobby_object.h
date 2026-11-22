#pragma once
#include <nlohmann/json.hpp>
#include "common/error_code.h"
#include <optional>
#include <unordered_map>
#include <vector>
#include <cstdint>
#include <string>
#include "data_layer/device/device_operation_result.h"

using json = nlohmann::json;
template <typename T>
class LobbyResult{
public:
    bool success; // 操作是否成功
    ErrorCode::Code errorCode; // 错误码，成功时为 ErrorCode::Code::SUCCESS
    std::string message; // 相关信息的字符串
    std::optional<T> data; // 可选的数据字段，成功时包含返回数据，失败时为 std::nullopt

public:

    static LobbyResult<T> Ok(const T& data){// 成功结果，包含数据
        return {true,ErrorCode::Code::SUCCESS,"success",data};
    }

    static LobbyResult<T>Error(ErrorCode::Code code){//错误结果，包含错误码和对应的错误信息
        return {false,code,ErrorCode::getMessage(code),std::nullopt};
    }
    // 业务层已有更具体的失败文案时用它透传(云端失败回执直接取这个 message)
    static LobbyResult<T>Error(ErrorCode::Code code, const std::string& message){
        return {false,code,message,std::nullopt};
    }
};

template <>
class LobbyResult<void>{
public:
    bool success; // 操作是否成功
    ErrorCode::Code errorCode; // 错误码，成功时为 ErrorCode::Code::SUCCESS
    std::string message; // 相关信息的字符串


public:

    static LobbyResult<void> Ok(){// 成功结果，包含数据
        return {true,ErrorCode::Code::SUCCESS,"success"};
    }

    static LobbyResult<void>Error(ErrorCode::Code code){//错误结果，包含错误码和对应的错误信息
        return {false,code,ErrorCode::getMessage(code)};
    }
};



class DeviceStatusQuery{
public:
    explicit DeviceStatusQuery(const json& j){
        // 从JSON对象中提取查询参数并初始化成员变量
        // 例如：
       
    }

    static DeviceStatusQuery createMqttObject(const json& j);

    static DeviceStatusQuery createHttpObject(const json& j);

    bool isValid() const {
        // 实现查询参数的验证逻辑，例如检查必需的字段是否存在，值是否在合理范围内等
        return true; // 返回true表示查询有效，false表示无效
    } 

    void setReqSource(std::string _reqSource) {
        reqSource = _reqSource;
    }

    std::string getReqSource() const {
        return reqSource;
    };

private:
    std::string reqSource;



private:
    
};

class SensorQuery {

};
class EnvironmentQuery {

};

class FrameQuery {
public:
    FrameQuery() = default;
    FrameQuery(const std::string& cameraId, const std::vector<uint8_t>& bmpData, int width, int height, int64_t timestamp)
        : cameraId_(cameraId), bmpData_(bmpData), width_(width), height_(height), timestamp_(timestamp) {}

    explicit FrameQuery(const nlohmann::json& j)
        : cameraId_(j.value("cameraId", "")) {
    }

    bool isValid() const {
        return !cameraId_.empty() && !bmpData_.empty();
    }

    const std::string& getCameraId() const { return cameraId_; }
    const std::vector<uint8_t>& getBmpData() const { return bmpData_; }
    int getWidth() const { return width_; }
    int getHeight() const { return height_; }
    int64_t getTimestamp() const { return timestamp_; }

private:
    std::string cameraId_;
    std::vector<uint8_t> bmpData_;
    int width_ = 0;
    int height_ = 0;
    int64_t timestamp_ = 0;
};

class HistoricalVideoQuery {
public:
    explicit HistoricalVideoQuery(const nlohmann::json& j){
        // 从JSON对象中提取查询参数并初始化成员变量
        // 例如：
        // cameraId = j.at("cameraId").get<std::string>();
        // timestamp = j.at("timestamp").get<std::string>();
    }


    bool isValid() const {
        // 实现查询参数的验证逻辑，例如检查必需的字段是否存在，值是否在合理范围内等
        return true; // 返回true表示查询有效，false表示无效
    } 
private:
    // std::string cameraId;
    // std::string timestamp; 
};

class AlarmQuery {
public:
    explicit AlarmQuery(const nlohmann::json& j){
        // 从JSON对象中提取查询参数并初始化成员变量
        // 例如：
        // cameraId = j.at("cameraId").get<std::string>();
        // timestamp = j.at("timestamp").get<std::string>();
    }


    bool isValid() const {
        // 实现查询参数的验证逻辑，例如检查必需的字段是否存在，值是否在合理范围内等
        return true; // 返回true表示查询有效，false表示无效
    } 
private:
    // std::string cameraId;
    // std::string timestamp; 
};

class DownloadHistoricalVideo {
public:
    explicit DownloadHistoricalVideo(const nlohmann::json& j){
        // 从JSON对象中提取查询参数并初始化成员变量
        // 例如：
        // cameraId = j.at("cameraId").get<std::string>();
        // timestamp = j.at("timestamp").get<std::string>();
    }


    bool isValid() const {
        // 实现查询参数的验证逻辑，例如检查必需的字段是否存在，值是否在合理范围内等
        return true; // 返回true表示查询有效，false表示无效
    } 
private:
    // std::string cameraId;
    // std::string timestamp; 
};

class DoorLockOperation {

};

class SolenoidValveOperation {
public:
    SolenoidValveOperation(const json& j);
    ~SolenoidValveOperation() = default;
    const std::string& getDeviceId() const;
    const std::string& getCmd() const;
    const std::string& getPlcId() const;
    const std::string& getReqSource() const;
    bool isValid();
private:
    std::string deviceId;
    std::string cmd;
    std::string plcId;
    std::string reqSource;
};

class SolenoidValveOperationResult {
public: 
    SolenoidValveOperationResult(const std::string& deviceId_, const std::string& plc_, int code_, const std::string& message_): deviceId(deviceId_), plc(plc_), code(code_), message(message_) {}
    ~SolenoidValveOperationResult() = default;
    static SolenoidValveOperationResult createResult(const DeviceOperationResult& result , const SolenoidValveOperation& operation ){
        return SolenoidValveOperationResult(
            operation.getDeviceId(),                
            operation.getPlcId(),                
            result.operationBool() ? 0 : -1,  
            result.getMessage()
        );
    }
    std::string getDeviceId() const { return deviceId; }
    std::string getPlc() const { return plc; }
    int getCode() const { return code; }
    std::string getMessage() const { return message; }
private:
    std::string deviceId;
    std::string plc;
    int code;
    std::string message;

};

class WashCarOperation {
public:
    WashCarOperation() = default;
    explicit WashCarOperation(const json& j);
    ~WashCarOperation() = default;

    std::string getBoxNo() const;
    std::string getPlcId() const;
    std::string getMode() const;
    std::string getPoint() const;
    std::string getReqSource() const;
    std::string getTime() const;
    std::string getProductId() const;
    std::string getDeviceNum() const;
    std::string getCameraId() const;
    const std::unordered_map<std::string, int>& getQueryPoints() const;
    bool isValid() const;
    void setReqSource(const std::string& reqSource_);

    // reqSource 只有两种取值: 云端命令 / 本地操作。
    // 维修模式互斥只拒云端命令, 这个判断收在这里 —— 不要在调用点比较字符串
    // (拼成 "mtqq" 不会报错, 只会让互斥静默失效)。
    bool isCloudCommand() const { return getReqSource() == "mqtt"; }
    bool isJogMode() const { return getMode() == "jog"; }
    bool isLocalCommand() const { return getReqSource() == "http"; }
    void markLocal() { setReqSource("http"); }

    void setBoxNo(const std::string& boxNo_);
    void setProductId(const std::string& id);
    void setDeviceNum(const std::string& num);
    void setCameraId(const std::string& cameraId_);
    void addQueryPoint(const std::string& name, int value);
    
    //点位解析辅助方法
    int getPointDecimal() const;
    std::string getPointType() const;

private:
    std::string boxNo ;
    std::string plcId;
    std::string mode;
    std::string point;
    std::string reqSource;
    std::string time;
    std::string productId = "93";
    std::string deviceNum = "11";
    std::string cameraId;
    std::unordered_map<std::string, int> queryPoints;
};

class WashCarOperationResult {
public:
    WashCarOperationResult() = default;
    WashCarOperationResult(const std::string& boxNo_, ErrorCode::Code code_, const std::string& message_)
        : boxNo(boxNo_), code(code_), message(message_) {}
    ~WashCarOperationResult() = default;

    static WashCarOperationResult createResult(bool success, const WashCarOperation& operation) {
        if (success) {
            return WashCarOperationResult(operation.getBoxNo(), ErrorCode::Code::SUCCESS, "success");
        } else {
            return WashCarOperationResult(operation.getBoxNo(), ErrorCode::Code::WASHCAR_PLC_COMMAND_FAILED, "fault");
        }
    }

    std::string getBoxNo() const { return boxNo; }
    ErrorCode::Code getCode() const { return code; }
    std::string getMessage() const { return message; }

    void setBoxNo(const std::string& v) { boxNo = v; }
    void setCode(ErrorCode::Code v) { code = v; }
    void setMessage(const std::string& v) { message = v; }

    int getCurrentStep() const { return currentStep; }
    void setCurrentStep(int v) { currentStep = v; }

    std::string getFaultCode() const { return faultCode; }
    void setFaultCode(const std::string& v) { faultCode = v; }

    std::string getFaultDescription() const { return faultDescription; }
    void setFaultDescription(const std::string& v) { faultDescription = v; }

    bool isCompleted() const { return code == ErrorCode::Code::SUCCESS && currentStep == 10; }
    bool hasFault() const { return code != ErrorCode::Code::SUCCESS; }

    void addStatusPoint(const std::string& name, int value) { status[name] = value; }
    void clearStatusPoints() { status.clear(); }
    const std::unordered_map<std::string, int>& getStatus() const { return status; }

    std::string toJson() const {
        json j;
        j["boxNo"] = boxNo;
        j["code"] = static_cast<int>(code);
        j["message"] = message;
        j["currentStep"] = currentStep;
        j["faultCode"] = faultCode;
        j["faultDescription"] = faultDescription;
        j["status"] = status;
        return j.dump();
    }

private:
    std::string boxNo;
    ErrorCode::Code code;
    std::string message;
    int currentStep{0};
    std::string faultCode;
    std::string faultDescription;
    std::unordered_map<std::string, int> status;
};

class CameraOperation {

};
class CameraConfiguration {

};
class BoxConfiguration {

};
class AIModelDeploy {

};
class AIModelEnable {

};
class AIModelDisable {

};
class AIModelUpdate {

};


#include <string>
#include <memory>
#include <chrono>

struct VideoFrame {
    // ===== 视频数据 =====
    // std::shared_ptr<cv::Mat> image;

    // ===== 元数据 =====
    std::string cameraId;
    std::string nvrId;

    std::chrono::system_clock::time_point timestamp;

    uint64_t frameIndex{0};
    bool isKeyFrame{false};

    // ===== 扩展空间 =====
    // 可扩展AI识别结果、报警标记等

    VideoFrame() = default;

    // VideoFrame(/*std::shared_ptr<cv::Mat> img,
    //            std::string camId,
    //            std::string nvr,
    //            uint64_t index,
    //            bool key*/)
    //     // : image(std::move(img)),
    //     //   cameraId(std::move(camId)),
    //     //   nvrId(std::move(nvr)),
    //     //   timestamp(std::chrono::system_clock::now()),
    //     //   frameIndex(index),
    //     //   isKeyFrame(key)
    // {}
};
