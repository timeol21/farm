#pragma once
#include "business_layer/command/http/http_types.h"

#include <nlohmann/json.hpp>
#include <string>
#include "common/config/config_settings.h"

class ILobbyService;
class ICommandService;




/**
 * @brief HTTP 控制器：路径 → 动作 → 命令服务 → 回执
 * 处理JSON请求的业务逻辑，与 HttpServer 解耦（只做协议翻译，解析交给命令服务）
 */

class HTTPController : public IHttpHandler {
public:

    // 响应里的 boxNo / plcId 是业务标识,由装配点注入,不在表现层读配置。
    HTTPController(ILobbyService& lobby, ICommandService& commands,
                   const cfg::HttpSettings& settings);

    /**
     * @brief 处理JSON请求
     * @param path 请求路径
     * @param payload 响应数据
     * @return HttpResponse
     */
    // 唯一入口。内部按路径分发到下面各 handleXxx。
    HttpResponse handle(const HttpRequest& request) override {
        return handleHttp(request.path, request.body);
    }

    // 保留公开:部分测试与旧调用点直接按"路径 + 正文"驱动,不必造 HttpRequest。
    HttpResponse handleHttp(const std::string& path, const std::string& payload);

private:
    ILobbyService& lobbyService;
    ICommandService& m_commands;
    cfg::HttpSettings m_settings;

private:
    // ===== 命令执行模板(私有成员, 不是自由函数) =====
    // 19 个 handler 原来的公共前缀收在这里:
    //   构造 WashCarOperation → setReqSource/ProductId/DeviceNum → isValid 检查
    //   → 调大厅的某个方法 → 失败统一拼 {"error": ...}
    // 方法类型与回执拼装都用模板参数推导, 头文件因此不必引入 lobby 的完整类型。
    template <typename Method, typename Shape>
    HttpResponse runCommand(Method method, const nlohmann::json& body,
                            const std::string& productId, const std::string& deviceNum, Shape shape);

    // 大多数回执就是 "200 + 一个 json", 这层包装省得每个 lambda 都写 {200, ....dump()}
    template <typename Method, typename Shape>
    HttpResponse runCommandJson(Method method, const nlohmann::json& body,
                                const std::string& productId, const std::string& deviceNum, Shape shape);

    // 命令类: 只组 CommandRequest 并拼回执, 解析/构造/校验都在命令服务里
    template <typename Shape>
    HttpResponse dispatchCommand(const char* action, const nlohmann::json& body,
                                 const std::string& productId, const std::string& deviceNum, Shape shape);

    // 四个"成功即返回 ack"的命令(驿公里), 回执形状一致, 只有动作名和日志标签不同
    HttpResponse handleAckCommand(const char* action, const char* tag, const nlohmann::json& body,
                                  const std::string& productId, const std::string& deviceNum);

    HttpResponse handleWashCarStart(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum);// 开始洗车

    HttpResponse handleWashCarStop(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum);

    HttpResponse handleWashCarReset(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum);

    HttpResponse handleWashCarStatus(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum);

    HttpResponse handleWashCarReadData(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum);

    HttpResponse handleWashCarChangeMode(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum);

    HttpResponse handleWashCarClearAlarm(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum);

    HttpResponse handleWashCarPoint(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum);

    HttpResponse handleWashCarQuery(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum);

    // 驿公里独有命令
    HttpResponse handleWashCarAbort(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum);
    HttpResponse handleWashCarStopWork(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum);
    HttpResponse handleWashCarStopService(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum);
    HttpResponse handleWashCarResetSafe(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum);

	//点位操作
	HttpResponse handlePointOnHttp(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum);
	HttpResponse handlePointOffHttp(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum);
	HttpResponse handlePointResetHttp(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum);
	HttpResponse handlePointStatusHttp(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum);
	HttpResponse handleClearAlarmHttp(const nlohmann::json& j, const std::string& productId, const std::string& deviceNum);
};
