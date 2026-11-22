#pragma once

#include <cstdint>
#include <string>

// 命令台账实体: 只留落库要存的列。
// 命令的"状态"没有使用场景(没有超时/补发状态机), 已从模型里去掉; 表里的 state 列保留为 0。
struct CommandEntity {

    CommandEntity() = default;
    // cmdId 由调用方(业务层)生成:数据行实体是被动容器, 不自己造主键。
    // 这样数据层也不需要"命令 ID 生成器"这种工具。
    CommandEntity(std::string cmdId, int type, std::string deviceId);
    ~CommandEntity() = default;

    std::string cmdId;
    std::string deviceId;
    int type = -1;   // 命令种类, 取值由业务层定义(见 Command::Type); -1 = 未设置,
                     // 写入前必须由业务层填, 读侧 Command::fromStorage(-1) 会判为非法值
    std::string content;
    int64_t createTime = 0;
    int64_t updateTime = 0;
};
