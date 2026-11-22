#include "presentation_layer/http_controller.h"

#include "business_layer/command/command_service.h"
#include "business_layer/lobby/lobby_object.h"
#include "business_layer/lobby/lobby_service.h"
#include "common/log/log_manager.h"
#include "data_layer/fx_plc/fx_plc_status.h"

#include <ctime>
#include <sstream>

// =============================================================================
// HTTP 业务命令适配器
//
// 19 个 handler 原来的结构是同一份模板抄 19 遍:
//     构造 WashCarOperation → setReqSource/ProductId/DeviceNum → isValid 检查
//     → 调 lobby 的某个方法 → 失败拼 {"error": ...} → 成功拼各自字段
// 现在把前三步和失败分支收进 runCommand(), handler 只保留"回执长什么样"。
//
// 这一层只做协议翻译: 路径/报文 → 业务调用 → JSON 回执。
// 真正的业务判定(维修互斥、启动准入、状态机)全在 lobby 与洗车服务里。
// =============================================================================

// localtime_r:localtime 用 static buffer,handleClient 是 detached thread,会并发覆盖
static std::string getCurrentTimeStr() {
    time_t now = time(nullptr);
    tm tm_buf{};
    localtime_r(&now, &tm_buf);
    char buf[32];
    snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d",
             tm_buf.tm_year + 1900,
             tm_buf.tm_mon + 1,
             tm_buf.tm_mday,
             tm_buf.tm_hour,
             tm_buf.tm_min,
             tm_buf.tm_sec);
    return std::string(buf);
}

static void parseHttpPath(const std::string& path, std::string& productId, std::string& deviceNum, std::string& command) {
    std::stringstream ss(path);
    std::string segment;
    std::vector<std::string> parts;
    while (std::getline(ss, segment, '/')) {
        if (!segment.empty()) {
            parts.push_back(segment);
        }
    }
    if (parts.size() >= 3) {
        productId = parts[0];
        deviceNum = parts[1];
        command = parts[2];
    }

    if (parts.size() == 4) {
        command = command + '/' + parts[3];
    }
}

// ===== 命令执行(私有成员模板) =====
// Data 由成员函数指针推导: 洗车命令是 WashCarOperationResult, changeMode 是 bool。
template <typename Method, typename Shape>
HttpResponse HTTPController::runCommand(Method method, const json& body,
                                               const std::string& productId, const std::string& deviceNum,
                                               Shape shape) {
    WashCarOperation operation(body);
    operation.setReqSource("http");
    operation.setProductId(productId);
    operation.setDeviceNum(deviceNum);

    if (!operation.isValid()) {
        return {400, R"({"error":"Invalid parameters"})"};
    }

    auto result = (lobbyService.*method)(operation);
    if (!result.success) {
        json err;
        err["error"] = result.message;
        return {500, err.dump()};
    }

    return shape(result.data.value(), body);
}

template <typename Method, typename Shape>
HttpResponse HTTPController::runCommandJson(Method method, const json& body,
                                                   const std::string& productId, const std::string& deviceNum,
                                                   Shape shape) {
    return runCommand(method, body, productId, deviceNum,
        [&shape](const auto& data, const json& b) {
            return HttpResponse{200, shape(data, b).dump()};
        });
}

// 命令类走这里: 适配器只管两件事 —— 组请求、拼回执。
// 报文的业务解析、reqSource 的取值、动作到业务方法的映射都在命令服务里。
template <typename Shape>
HttpResponse HTTPController::dispatchCommand(const char* action, const json& body,
                                             const std::string& productId, const std::string& deviceNum,
                                             Shape shape) {
    CommandRequest request;
    request.channel = Channel::Http;
    request.action = action;
    request.payload = body.dump();
    request.productId = productId;
    request.deviceNum = deviceNum;

    const CommandOutcome outcome = m_commands.dispatch(request, lobbyService);
    if (!outcome.ok || !outcome.washcar.has_value()) {
        const int status = (outcome.code == 400) ? 400 : 500;
        json err;
        err["error"] = outcome.message.empty() ? "failed" : outcome.message;
        return {status, err.dump()};
    }
    return shape(*outcome.washcar);
}

HttpResponse HTTPController::handleAckCommand(const char* action, const char* tag, const json& body,
                                              const std::string& productId, const std::string& deviceNum) {
    LOG_INFO(std::string("[HTTP] ") + tag + ", productId=" + productId
             + ", deviceNum=" + deviceNum + ", payload=" + body.dump());
    return dispatchCommand(action, body, productId, deviceNum,
        [this](const WashCarOperationResult&) -> HttpResponse {
            json resp;
            resp["message"] = "success";
            resp["plcId"] = m_settings.plcId;
            resp["boxNo"] = m_settings.boxNo;
            resp["time"] = getCurrentTimeStr();
            return {200, resp.dump()};
        });
}

HTTPController::HTTPController(ILobbyService& lobby, ICommandService& commands,
                               const cfg::HttpSettings& settings)
    : lobbyService(lobby), m_commands(commands), m_settings(settings) {
}

HttpResponse HTTPController::handleHttp(const std::string& path, const std::string& payload) {
    std::string productId, deviceNum, command;
    parseHttpPath(path, productId, deviceNum, command);
    LOG_INFO(std::string("[HTTP] request path=") + path
             + ", productId=" + productId
             + ", deviceNum=" + deviceNum
             + ", command=" + command
             + ", payload=" + payload);

    nlohmann::json j;
    try {
        j = nlohmann::json::parse(payload);
    } catch (...) {
        LOG_ERROR(std::string("[HTTP] invalid JSON, path=") + path + ", payload=" + payload);
        return {400, R"({"error":"Invalid JSON"})"};
    }

    // 路由表: 加一条命令只在这里加一行, 不用再改 if-else 链。
    // 表放在成员函数里, 才允许取私有成员函数的地址。
    struct Route {
        const char* command;
        HttpResponse (HTTPController::*handler)(const nlohmann::json&, const std::string&, const std::string&);
    };
    static const Route kRoutes[] = {
        {"washcar/start",       &HTTPController::handleWashCarStart},
        {"washcar/stop",        &HTTPController::handleWashCarStop},
        {"washcar/reset",       &HTTPController::handleWashCarReset},
        {"washcar/status",      &HTTPController::handleWashCarStatus},
        {"washcar/readData",    &HTTPController::handleWashCarReadData},
        {"washcar/changeMode",  &HTTPController::handleWashCarChangeMode},
        {"washcar/clearAlarm",  &HTTPController::handleWashCarClearAlarm},
        {"washcar/point",       &HTTPController::handleWashCarPoint},
        {"washcar/query",       &HTTPController::handleWashCarQuery},
        // 驿公里独有
        {"washcar/abort",       &HTTPController::handleWashCarAbort},
        {"washcar/stopWork",    &HTTPController::handleWashCarStopWork},
        {"washcar/stopService", &HTTPController::handleWashCarStopService},
        {"washcar/resetSafe",   &HTTPController::handleWashCarResetSafe},
        // 点位操作
        {"point/on",            &HTTPController::handlePointOnHttp},
        {"point/off",           &HTTPController::handlePointOffHttp},
        {"point/reset",         &HTTPController::handlePointResetHttp},
        {"point/status",        &HTTPController::handlePointStatusHttp},
        {"alarm/clear",         &HTTPController::handleClearAlarmHttp},
    };

    // 兜异常放在路由这一层: 任何 handler 抛出的异常都不能打出 HTTP 工作线程,
    // 否则 std::terminate 会把整台盒子带走(PLC 采集和云端链路一起断)。
    try {
        for (const auto& route : kRoutes) {
            if (command == route.command) {
                return (this->*(route.handler))(j, productId, deviceNum);
            }
        }
    } catch (const std::exception& e) {
        LOG_ERROR(std::string("[HTTP] handler failed, path=") + path + ", error=" + e.what());
        return {500, R"({"error":"Internal server error"})"};
    }

    LOG_WARNING(std::string("[HTTP] unknown command, path=") + path);
    return {404, R"({"error":"Not found"})"};
}

// ===== 驿公里独有命令 =====

HttpResponse HTTPController::handleWashCarAbort(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum) {
    return handleAckCommand("washcar/abort", "handleWashCarAbort (yiGongLi m206)", j, productId, deviceNum);
}

HttpResponse HTTPController::handleWashCarStopWork(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum) {
    return handleAckCommand("washcar/stopWork", "handleWashCarStopWork (yiGongLi m501)", j, productId, deviceNum);
}

HttpResponse HTTPController::handleWashCarStopService(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum) {
    return handleAckCommand("washcar/stopService", "handleWashCarStopService (yiGongLi m510)", j, productId, deviceNum);
}

HttpResponse HTTPController::handleWashCarResetSafe(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum) {
    return handleAckCommand("washcar/resetSafe", "handleWashCarResetSafe (yiGongLi m203)", j, productId, deviceNum);
}

// ===== 洗车命令 =====

HttpResponse HTTPController::handleWashCarStart(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum) {
    LOG_INFO(std::string("[HTTP] handleWashCarStart, productId=") + productId + ", deviceNum=" + deviceNum + ", payload=" + j.dump());
    return dispatchCommand("washcar/start", j, productId, deviceNum,
        [this](const WashCarOperationResult& data) -> HttpResponse {
            if (data.getCode() == ErrorCode::Code::WASHCAR_JOG_EXECUTING) {
                return {403, R"({"message":"jog executing"})"};
            }
            json resp;
            resp["plcId"] = m_settings.plcId;
            resp["boxNo"] = m_settings.boxNo;
            resp["time"] = getCurrentTimeStr();
            resp["faults"] = json::array({{{"code", static_cast<int>(data.getCode())}, {"msg", data.getMessage()}}});
            return {200, resp.dump()};
        });
}

HttpResponse HTTPController::handleWashCarStop(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum) {
    LOG_INFO(std::string("[HTTP] handleWashCarStop, productId=") + productId + ", deviceNum=" + deviceNum + ", payload=" + j.dump());
    return dispatchCommand("washcar/stop", j, productId, deviceNum,
        [this](const WashCarOperationResult& data) -> HttpResponse {
            json resp;
            resp["m0"] = 1;
            resp["plcId"] = m_settings.plcId;
            resp["boxNo"] = m_settings.boxNo;
            resp["time"] = getCurrentTimeStr();
            resp["faults"] = json::array({{{"code", static_cast<int>(data.getCode())}, {"msg", data.getMessage()}}});
            return {200, resp.dump()};
        });
}

HttpResponse HTTPController::handleWashCarReset(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum) {
    LOG_INFO(std::string("[HTTP] handleWashCarReset, productId=") + productId + ", deviceNum=" + deviceNum + ", payload=" + j.dump());
    return dispatchCommand("washcar/reset", j, productId, deviceNum,
        [this, &j](const WashCarOperationResult& data) -> HttpResponse {
            if (data.getCode() == ErrorCode::Code::WASHCAR_JOG_EXECUTING) {
                return {403, R"({"message":"jog executing"})"};
            }
            std::string pointName = "all";
            if (j.contains("point")) {
                pointName = j["point"].get<std::string>();
            }
            json resp;
            resp[pointName] = 0;
            resp["plcId"] = m_settings.plcId;
            resp["boxNo"] = m_settings.boxNo;
            resp["time"] = getCurrentTimeStr();
            resp["faults"] = json::array({{{"code", static_cast<int>(data.getCode())}, {"msg", data.getMessage()}}});
            return {200, resp.dump()};
        });
}

HttpResponse HTTPController::handleWashCarStatus(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum) {
    LOG_INFO(std::string("[HTTP] handleWashCarStatus, productId=") + productId + ", deviceNum=" + deviceNum + ", payload=" + j.dump());
    return runCommandJson(&ILobbyService::getWashCarStatus, j, productId, deviceNum,
        [](const WashCarOperationResult& data, const json&) {
            json resp;
            resp["code"] = static_cast<int>(data.getCode());
            resp["message"] = data.getMessage();
            resp["step"] = data.getCurrentStep();
            return resp;
        });
}

HttpResponse HTTPController::handleWashCarReadData(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum) {
    LOG_INFO(std::string("[HTTP] handleWashCarReadData, productId=") + productId + ", deviceNum=" + deviceNum + ", payload=" + j.dump());
    return runCommand(&ILobbyService::getWashCarStatus, j, productId, deviceNum,
        [this](const WashCarOperationResult& data, const json&) -> HttpResponse {
            const std::vector<FxPlcStatus> fxList = lobbyService.viewPlcStatus();
            if (fxList.empty()) {
                return {400, R"({"error":"no plc"})"};
            }

            auto fx = fxList.front();
            uint16_t d142 = 0;
            bool y74 = false, y51 = false, y50 = false, y52 = false;
            bool m1 = false, m187 = false;

            fx.getDRegister(142, d142);
            fx.getYBit(74, y74);
            fx.getYBit(51, y51);
            fx.getYBit(50, y50);
            fx.getYBit(52, y52);
            fx.getMBit(1, m1);
            fx.getMBit(187, m187);

            std::string response = "{\"d142\":" + std::to_string(d142) +
                ",\"y74\":" + (y74 ? "1" : "0") +
                ",\"y51\":" + (y51 ? "1" : "0") +
                ",\"y50\":" + (y50 ? "1" : "0") +
                ",\"y52\":" + (y52 ? "1" : "0") +
                ",\"m1\":" + (m1 ? "1" : "0") +
                ",\"m187\":" + (m187 ? "1" : "0") +
                ",\"code\":" + std::to_string(static_cast<int>(data.getCode())) +
                ",\"message\":\"" + data.getMessage() + "\"}";

            return {200, response};
        });
}

HttpResponse HTTPController::handleWashCarChangeMode(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum) {
    LOG_INFO(std::string("[HTTP] handleWashCarChangeMode, productId=") + productId + ", deviceNum=" + deviceNum + ", payload=" + j.dump());
    return runCommand(&ILobbyService::changeMode, j, productId, deviceNum,
        [](const bool&, const json&) -> HttpResponse {
            return {200, R"({"code":0,"message":"success"})"};
        });
}

HttpResponse HTTPController::handleWashCarClearAlarm(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum) {
    LOG_INFO(std::string("[HTTP] handleWashCarClearAlarm, productId=") + productId + ", deviceNum=" + deviceNum + ", payload=" + j.dump());
    return runCommand(&ILobbyService::clearAlarmHttp, j, productId, deviceNum,
        [](const WashCarOperationResult& data, const json&) -> HttpResponse {
            return {200, "{\"code\":" + std::to_string(static_cast<int>(data.getCode()))
                       + ",\"message\":\"" + data.getMessage() + "\"}"};
        });
}

// ===== 点位操作 =====

HttpResponse HTTPController::handlePointOnHttp(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum) {
    LOG_INFO(std::string("[HTTP] handlePointOnHttp, productId=") + productId + ", deviceNum=" + deviceNum + ", point=" + (j.contains("point") ? j["point"].dump() : "null"));
    return runCommandJson(&ILobbyService::pointOnHttp, j, productId, deviceNum,
        [this](const WashCarOperationResult& data, const json& body) {
            std::string pointName = body.contains("point") ? body["point"].get<std::string>() : "unknown";
            json resp;
            resp[pointName] = 1;
            resp["plcId"] = m_settings.plcId;
            resp["time"] = getCurrentTimeStr();
            resp["faults"] = json::array({{{"code", static_cast<int>(data.getCode())}, {"msg", data.getMessage()}}});
            return resp;
        });
}

HttpResponse HTTPController::handlePointOffHttp(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum) {
    LOG_INFO(std::string("[HTTP] handlePointOffHttp, productId=") + productId + ", deviceNum=" + deviceNum + ", point=" + (j.contains("point") ? j["point"].dump() : "null"));
    return runCommandJson(&ILobbyService::pointOffHttp, j, productId, deviceNum,
        [this](const WashCarOperationResult& data, const json& body) {
            std::string pointName = body.contains("point") ? body["point"].get<std::string>() : "unknown";
            json resp;
            resp[pointName] = 0;
            resp["plcId"] = m_settings.plcId;
            resp["time"] = getCurrentTimeStr();
            resp["faults"] = json::array({{{"code", static_cast<int>(data.getCode())}, {"msg", data.getMessage()}}});
            return resp;
        });
}

HttpResponse HTTPController::handlePointResetHttp(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum) {
    LOG_INFO(std::string("[HTTP] handlePointResetHttp, productId=") + productId + ", deviceNum=" + deviceNum + ", point=" + (j.contains("point") ? j["point"].dump() : "null"));
    return runCommandJson(&ILobbyService::pointResetHttp, j, productId, deviceNum,
        [this](const WashCarOperationResult& data, const json& body) {
            std::string pointName = body.contains("point") ? body["point"].get<std::string>() : "all";
            json resp;
            resp[pointName] = 0;
            resp["plcId"] = m_settings.plcId;
            resp["time"] = getCurrentTimeStr();
            resp["faults"] = json::array({{{"code", static_cast<int>(data.getCode())}, {"msg", data.getMessage()}}});
            return resp;
        });
}

HttpResponse HTTPController::handlePointStatusHttp(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum) {
    LOG_INFO(std::string("[HTTP] handlePointStatusHttp, productId=") + productId + ", deviceNum=" + deviceNum + ", point=" + (j.contains("point") ? j["point"].dump() : "null"));
    return runCommandJson(&ILobbyService::pointStatusHttp, j, productId, deviceNum,
        [this](const WashCarOperationResult& data, const json& body) {
            const auto& status = data.getStatus();
            std::string pointName = body.contains("point") ? body["point"].get<std::string>() : "all";

            json resp;
            if (pointName == "all") {
                resp["point"] = status;
            } else {
                int pointValue = 0;
                if (status.count(pointName)) {
                    pointValue = status.at(pointName);
                }
                resp[pointName] = pointValue;
            }
            resp["plcId"] = m_settings.plcId;
            resp["time"] = getCurrentTimeStr();
            resp["faults"] = json::array({{{"code", static_cast<int>(data.getCode())}, {"msg", data.getMessage()}}});
            return resp;
        });
}

HttpResponse HTTPController::handleClearAlarmHttp(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum) {
    LOG_INFO(std::string("[HTTP] handleClearAlarmHttp, productId=") + productId + ", deviceNum=" + deviceNum + ", payload=" + j.dump());
    return runCommandJson(&ILobbyService::clearAlarmHttp, j, productId, deviceNum,
        [this](const WashCarOperationResult&, const json&) {
            json resp;
            resp["m0"] = 0;
            resp["m100"] = 1;
            resp["plcId"] = m_settings.plcId;
            resp["time"] = getCurrentTimeStr();
            resp["faults"] = json::array({{{"code", 0}, {"msg", ""}}});
            return resp;
        });
}

// ===== 兼容入口: 按报文里的键再分一次 =====

HttpResponse HTTPController::handleWashCarPoint(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum) {
    LOG_INFO(std::string("[HTTP] handleWashCarPoint, payload=") + j.dump());
    if (j.contains("point on")) return handlePointOnHttp(j, productId, deviceNum);
    if (j.contains("point off")) return handlePointOffHttp(j, productId, deviceNum);
    if (j.contains("point reset")) return handlePointResetHttp(j, productId, deviceNum);
    return {400, R"({"error":"Invalid parameters"})"};
}

HttpResponse HTTPController::handleWashCarQuery(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum) {
    LOG_INFO(std::string("[HTTP] handleWashCarQuery, payload=") + j.dump());
    if (j.contains("point stauts")) return handlePointStatusHttp(j, productId, deviceNum);
    return {400, R"({"error":"Invalid parameters"})"};
}
