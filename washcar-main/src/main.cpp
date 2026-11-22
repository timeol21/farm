// =============================================================================
// 【占位文件 · 当前不参与编译】
//
// 真正的程序入口是 src/tests/main_test.cpp(装配点:读配置 → 构造服务 → 起线程)。
// 这个文件不在 src/CMakeLists.txt 的 SRC_FILES 里,改它不会有任何效果。
//
// 保留原因:早期曾计划"整理完成后把入口挪到根目录的 main.cpp"。
// 现在入口已定在 src/tests/main_test.cpp, 这个文件仅作历史占位, 不要往这里加逻辑。
// =============================================================================
#include <iostream>
#include "business_layer/lobby/lobby_service.h"
#include "business_layer/command/http/http_server.h"
int main(){

    LobbyService lobbyService;
    std::cout << "Creating lobby..." << std::endl;

     HTTPController controller = HTTPController(lobbyService); //不允许使用抽象类类型 "IController" 的对象:

    
    HttpServer httpServer("0.0.0.0", 8080, controller); // const char [8]

    httpServer.start();

    while (true) {} 
    
    return 0;
};
