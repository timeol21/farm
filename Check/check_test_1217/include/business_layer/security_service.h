#ifndef CHECK_BUSINESS_SECURITY_SERVICE_H
#define CHECK_BUSINESS_SECURITY_SERVICE_H

#include <string>

#include "common/contract/business_message.h"

namespace check
{

/*
    业务层 · 安全服务
    统一完成参数校验、权限校验、身份校验。
    仅被大厅调用（其他模块不得直接使用）。
*/
class SecurityService
{
public:
    SecurityService() = default;

    // 校验通过返回 true；失败时 reason 带原因
    bool check(const BusinessMessage& message, std::string& reason);

private:
    bool checkSchema(const BusinessMessage& message, std::string& reason);
};

} // namespace check

#endif // CHECK_BUSINESS_SECURITY_SERVICE_H
