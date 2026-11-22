#pragma once

#include "common/config/config_settings.h"

#include <chrono>
#include <mutex>
#include <string>
#include <unordered_map>

// 本地配置台登录。只服务局域网/单盒,不做多用户 RBAC。
// 密码用 PBKDF2-SHA256 存 config.json 的 admin.passwordHash;
// 为空时使用内置默认密码 washcar,页面会提示修改。
class AuthService {
public:
    // 账号信息由装配点注入(见 common/config/config_settings.h 的 AuthSettings)。
    // 注意:passwordHash 会被 setPasswordHashInMemory 在改密后回写,不要把它当只读配置用。
    explicit AuthService(const cfg::AuthSettings& settings);

    bool login(const std::string& username, const std::string& password,
               std::string& token, std::string& error);
    bool validate(const std::string& token, std::string& username) const;
    void logout(const std::string& token);

    bool usingDefaultPassword() const { return m_defaultPassword; }
    bool verifyPassword(const std::string& password) const;
    static std::string makePasswordHash(const std::string& password);
    void setPasswordHashInMemory(const std::string& hash);

    static std::string extractToken(const std::string& cookieHeader);
    static std::string sessionCookie(const std::string& token, bool clear = false);

private:
    struct Session {
        std::string username;
        std::chrono::steady_clock::time_point expires;
    };

    mutable std::mutex m_mutex;
    std::unordered_map<std::string, Session> m_sessions;
    // 用户名来自配置切片(启动时读一次);密码哈希由 setPasswordHashInMemory 维护,改密后立即生效。
    cfg::AuthSettings m_settings;
    std::string m_passwordHash;
    bool m_defaultPassword = false;
};
