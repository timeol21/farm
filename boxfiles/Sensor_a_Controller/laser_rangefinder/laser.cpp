#include <iostream>           // 一组两个测距仪，循环单次，真多线程 已测试，有一点点误差   g++ laser.cpp -o laser -std=c++11 -pthread
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>
#include <cstring>
#include <iomanip>
#include <chrono>
#include <thread>
#include <cstdlib>
#include <errno.h>
#include <fstream>
#include <sstream>
#include <string>
#include <ctime>
#include <signal.h>
#include <atomic> 
#include <iomanip> 

using namespace std; 

// 核心参数
// const char* SERIAL_PORT = "/dev/ttyS1";
const int BAUDRATE = B115200;
const int BUFFER_SIZE = 1024;
const int POWER_ON_DELAY_MS = 150;
const int READ_TIMEOUT_MS = 4000;

// ===================== 双测距仪新增配置 =====================
const char* SERIAL_PORT1 = "/dev/ttyS1";   // 测距仪1端口
const char* SERIAL_PORT2 = "/dev/ttyS2";   // 测距仪2端口
atomic<bool> g_dual_running{false};        // 双机同步运行标志
// ===========================================================

atomic<bool> g_parse_exit_flag{false};
atomic<bool> g_parse_completed{false};

// 全局句柄 & 状态
static int g_serial_fd = -1;
static std::ofstream g_outfile;
static bool g_is_running = false;
static int g_frame_count = 0;

// 信号处理：Ctrl+C 优雅退出
void handleSignal(int sig);

// 串口赋权
bool grantSerialPortPermission() {
    std::cout << "=== Step 0: Grant serial port permission ===" << std::endl;

    // 给两个口都赋权
    std::string chmod_cmd1 = "chmod 666 " + std::string(SERIAL_PORT1);
    std::string chmod_cmd2 = "chmod 666 " + std::string(SERIAL_PORT2);
    system(chmod_cmd1.c_str());
    system(chmod_cmd2.c_str());

    std::cout << "Success: Permission granted to both ports" << std::endl;
    return true;
}
// 初始化串口
int initSerialPort(const char* port) {
    int fd = open(port, O_RDWR | O_NOCTTY);
    if (fd == -1) {
        std::cerr << "Error: Failed to open " << port << std::endl;
        return -1;
    }

    struct termios tty;
    memset(&tty, 0, sizeof(tty));
    if (tcgetattr(fd, &tty) != 0) {
        std::cerr << "Error: Get serial attr failed" << std::endl;
        close(fd);
        return -1;
    }

    cfsetospeed(&tty, BAUDRATE);
    cfsetispeed(&tty, BAUDRATE);
    tty.c_cflag &= ~PARENB;
    tty.c_cflag &= ~CSTOPB;
    tty.c_cflag &= ~CSIZE;
    tty.c_cflag |= CS8;
    tty.c_cflag &= ~CRTSCTS;

    tty.c_cflag |= CREAD | CLOCAL;

    tty.c_lflag = 0;
    tty.c_oflag = 0;
    tty.c_iflag = 0;

    tty.c_cc[VTIME] = 0;
    tty.c_cc[VMIN] = 0;

    if (tcsetattr(fd, TCSANOW, &tty) != 0) {
        std::cerr << "Error: Set serial attr failed" << std::endl;
        close(fd);
        return -1;
    }
    tcflush(fd, TCIOFLUSH);

    std::cout << "Success: Serial port initialized: " << port << endl;
    return fd;
}

// 计算校验和（按你模组协议，不包含帧头 0xAA）
static unsigned char calculateChecksum(const unsigned char* packet, int length) {
    unsigned char sum = 0;
    // 校验和计算：从第1字节开始到倒数第2字节结束
    for (int i = 1; i < length - 1; ++i) {
        sum += packet[i];
    }
    return sum;
}

// 发送连续测量报文
bool sendContinuousMeasurePacket(int fd) {
    unsigned char measure_packet[] = {0xAA, 0x00, 0x00, 0x20, 0x00, 0x01, 0x00, 0x04, 0x25};

    std::cout << "\n[Sending Continuous Measure Packet] (" << sizeof(measure_packet) << " bytes): ";
    for (int i = 0; i < sizeof(measure_packet); i++) {
        std::cout << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << (int)measure_packet[i] << " ";
    }
    std::cout << std::dec << std::endl;

    int bytes_written = write(fd, measure_packet, sizeof(measure_packet));
    if (bytes_written != sizeof(measure_packet)) {
        std::cerr << "Error: Send failed (" << bytes_written << "/" << sizeof(measure_packet) << " bytes)" << std::endl;
        return false;
    }
    return true;
}

// 发送停止报文 0X58 (大写X)
bool sendStopContinuousPacket(int fd) {
    unsigned char stop_packet[] = {0X58};

    std::cout << "\n[Sending Stop Continuous Packet] (" << sizeof(stop_packet) << " bytes): ";
    for (int i = 0; i < sizeof(stop_packet); i++) {
        std::cout << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << (int)stop_packet[i] << " ";
    }
    std::cout << std::dec << std::endl;

    int bytes_written = write(fd, stop_packet, sizeof(stop_packet));
    if (bytes_written != sizeof(stop_packet)) {
        std::cerr << "Error: Send stop failed (" << bytes_written << "/" << sizeof(stop_packet) << " bytes)" << std::endl;
        return false;
    }
    return true;
}

// 发送单次测量指令（非连续模式）
bool sendSingleMeasurePacket(int fd) {
    //  (单次触发测量)
    unsigned char single_packet[9] = {0xAA, 0x00, 0x00, 0x20, 0x00, 0x01, 0x00, 0x02, 0x23};
    single_packet[8] = calculateChecksum(single_packet, sizeof(single_packet));

    //std::cout << "\n[Sending Single Measure Packet] (" << sizeof(single_packet) << " bytes): ";
    // for (int i = 0; i < sizeof(single_packet); i++) {
    //     std::cout << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << (int)single_packet[i] << " ";
    // }
    // std::cout << std::dec << std::endl;

    int bytes_written = write(fd, single_packet, sizeof(single_packet));
    if (bytes_written != sizeof(single_packet)) {
        std::cerr << "Error: Send single measure failed" << endl;
        return false;
    }
    return true;
}

// 单个设备独立测量线程（真正并行）
// ==============================
void singleDeviceTask(int fd, ofstream& outfile, atomic<bool>& running, int interval_ms)
{
    int local_frame = 0;
    unsigned char buf[BUFFER_SIZE] = {0};
    int pos = 0;

    while (running) {
        auto start = chrono::steady_clock::now();

        // 【独立发送】每个设备自己发指令
        sendSingleMeasurePacket(fd);

        bool recv = false;
        auto wait_end = start + chrono::milliseconds(interval_ms);

        while (chrono::steady_clock::now() < wait_end && running) {
            int r = read(fd, buf + pos, BUFFER_SIZE - pos);
            if (r > 0) {
                pos += r;
                while (pos >= 13 && !recv) {
                    if (buf[0] == 0xAA && buf[3] == 0x22) {
                        local_frame++;
                        auto now = chrono::system_clock::now();
                        time_t t = chrono::system_clock::to_time_t(now);
                        auto ms = chrono::duration_cast<chrono::milliseconds>(now.time_since_epoch()) % 1000;
                        char tb[30]; strftime(tb, sizeof(tb), "%Y-%m-%d %H:%M:%S", localtime(&t));
                        stringstream ss; ss << tb << "." << setw(3) << setfill('0') << ms.count();

                        outfile << ss.str() << " INFO [Frame " << local_frame << "] : ";
                        for (int i=0;i<13;i++) outfile << hex << uppercase << setw(2) << setfill('0') << (int)buf[i] << " ";
                        outfile << dec << endl; outfile.flush();

                        memmove(buf, buf+13, pos-13); pos-=13;
                        recv = true;
                    } else { memmove(buf, buf+1, pos-1); pos--; }
                }
            }
            usleep(200);
        }
    }
}

// 双机任务：启动两个独立并行线程
// ==============================
void dualMeasureTask(int fd1, int fd2, int interval_ms)
{
    ofstream out1("load1.txt", ios::app);
    ofstream out2("load2.txt", ios::app);

    // 两个设备完全独立并行运行
    thread t1(singleDeviceTask, fd1, ref(out1), ref(g_dual_running), interval_ms);
    thread t2(singleDeviceTask, fd2, ref(out2), ref(g_dual_running), interval_ms);

    t1.detach();
    t2.detach();

    // 等待运行标志停止
    while (g_dual_running) {
        this_thread::sleep_for(chrono::milliseconds(200));
    }

    out1.close();
    out2.close();

    cout << "Dual measure task stopped（真正并行模式）" << endl;
}

// 发送 开启激光 指令（对应文档 0xZZ=0x01）
bool sendLaserOnPacket(int fd) {
    // 按文档格式构造：Head(0xAA) RW/Addr(0x00) Register(0x01BE) PayloadCount(0x0001) Payload(0x00, 0x01)
    unsigned char laser_on_packet[9] = {0xAA, 0x00, 0x01, 0xBE, 0x00, 0x01, 0x00, 0x01, 0x00};
    // 计算并填充校验和
    laser_on_packet[8] = calculateChecksum(laser_on_packet, sizeof(laser_on_packet));

    std::cout << "\n[Sending Laser On Packet] (" << sizeof(laser_on_packet) << " bytes): ";
    for (int i = 0; i < sizeof(laser_on_packet); i++) {
        std::cout << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << (int)laser_on_packet[i] << " ";
    }
    std::cout << std::dec << std::endl;

    int bytes_written = write(fd, laser_on_packet, sizeof(laser_on_packet));
    if (bytes_written != sizeof(laser_on_packet)) {
        std::cerr << "Error: Send laser on failed (" << bytes_written << "/" << sizeof(laser_on_packet) << " bytes)" << std::endl;
        return false;
    }
    return true;
}

// 发送 关闭激光 指令（对应文档 0xZZ=0x00）
bool sendLaserOffPacket(int fd) {
    // 按文档格式构造：Head(0xAA) RW/Addr(0x00) Register(0x01BE) PayloadCount(0x0001) Payload(0x00, 0x00)
    unsigned char laser_off_packet[9] = {0xAA, 0x00, 0x01, 0xBE, 0x00, 0x01, 0x00, 0x00, 0x00};
    // 计算并填充校验和
    laser_off_packet[8] = calculateChecksum(laser_off_packet, sizeof(laser_off_packet));

    std::cout << "\n[Sending Laser Off Packet] (" << sizeof(laser_off_packet) << " bytes): ";
    for (int i = 0; i < sizeof(laser_off_packet); i++) {
        std::cout << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << (int)laser_off_packet[i] << " ";
    }
    std::cout << std::dec << std::endl;

    int bytes_written = write(fd, laser_off_packet, sizeof(laser_off_packet));
    if (bytes_written != sizeof(laser_off_packet)) {
        std::cerr << "Error: Send laser off failed (" << bytes_written << "/" << sizeof(laser_off_packet) << " bytes)" << std::endl;
        return false;
    }
    return true;
}

void handleSignal(int sig) {
    cout << "\n>>> Ctrl+C Pressed <<<" << endl;
    cout << "Waiting for parsing thread to finish all new data..." << endl;

    // 停止测量
    g_is_running = false;
    sendStopContinuousPacket(g_serial_fd);
    this_thread::sleep_for(chrono::milliseconds(200));

    // 通知解析线程退出
    g_parse_exit_flag = true;

    // 等待解析完成
    while (!g_parse_completed) {
        this_thread::sleep_for(chrono::milliseconds(50));
    }

    // 关闭资源
    if (g_outfile.is_open()) g_outfile.close();
    if (g_serial_fd != -1) close(g_serial_fd);

    cout << "All resources closed. Program exit safely." << endl;
    exit(0);
}

// ###########################################################################
// 循环单次测量线程（严格固定周期版）
// 周期时间 直接在这里修改！单位：毫秒
// 例如：3000 = 3秒一次  ｜ 1000=1秒 ｜ 500=0.5秒
#define FIXED_LOOP_INTERVAL 1000
// ###########################################################################

// 单次模式读取有效帧并写入日志（带毫秒级时间戳+帧序号）
void loopSingleMeasure(int fd, std::ofstream& outfile) {
    unsigned char buffer[BUFFER_SIZE];
    int buffer_pos = 0;
    int local_frame_count = 0;

    auto next_run_time = std::chrono::steady_clock::now();

    while (g_is_running) {
        sendSingleMeasurePacket(fd);

        auto timeout_end = std::chrono::steady_clock::now() + std::chrono::milliseconds(FIXED_LOOP_INTERVAL);
        bool frame_received = false;

        while (std::chrono::steady_clock::now() < timeout_end && g_is_running) {
            int bytes_read = read(fd, buffer + buffer_pos, BUFFER_SIZE - buffer_pos);
            if (bytes_read > 0) {
                buffer_pos += bytes_read;

                while (buffer_pos >= 13 && g_is_running && !frame_received) {
                    if (buffer[0] == 0xAA && buffer[3] == 0x22) {
                        local_frame_count++;

                        auto now = std::chrono::system_clock::now();
                        std::time_t now_t = std::chrono::system_clock::to_time_t(now);
                        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;

                        char time_buf[30];
                        strftime(time_buf, sizeof(time_buf), "%Y-%m-%d %H:%M:%S", localtime(&now_t));
                        std::stringstream ss;
                        ss << time_buf << "." << std::setw(3) << std::setfill('0') << ms.count();
                        std::string full_time = ss.str();

                        outfile << full_time
                                << " INFO [Frame " << local_frame_count << "] : ";
                        for (int i = 0; i < 13; i++) {
                            outfile << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << (int)buffer[i] << " ";
                        }
                        outfile << std::dec << endl;
                        outfile.flush();

                        cout << "[" << full_time << "] Single Frame " << local_frame_count << " -> saved" << endl;

                        memmove(buffer, buffer + 13, buffer_pos - 13);
                        buffer_pos -= 13;
                        frame_received = true;
                    } else {
                        memmove(buffer, buffer + 1, buffer_pos - 1);
                        buffer_pos -= 1;
                    }
                }
            } else {
                usleep(200);
            }
        }
    }

    cout << "loopSingleMeasure thread exit" << endl;
}


// 连续模式读取有效帧并写入日志（带毫秒级时间戳+帧序号）
void readAndWriteContinuous(int fd, std::ofstream& outfile)
{
    unsigned char buffer[BUFFER_SIZE];
    int buffer_pos = 0;
    auto start_time = std::chrono::steady_clock::now();

    while (g_is_running)
    {
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start_time).count();

        if (elapsed > READ_TIMEOUT_MS)
        {
            std::cerr << "Warning: No valid data received for " << READ_TIMEOUT_MS << "ms" << std::endl;
            start_time = std::chrono::steady_clock::now();
        }

        int bytes_read = read(fd, buffer + buffer_pos, BUFFER_SIZE - buffer_pos);
        if (bytes_read > 0)
        {
            buffer_pos += bytes_read;
            start_time = std::chrono::steady_clock::now();

            // 循环解析完整13字节帧
            while (buffer_pos >= 13 && g_is_running)
            {
                // 正确帧：帧头AA + 功能码22
                if (buffer[0] == 0xAA && buffer[3] == 0x22)
                {
                    g_frame_count++;

                    // ===================== 毫秒级时间戳 =====================
                    auto now = std::chrono::system_clock::now();
                    std::time_t now_t = std::chrono::system_clock::to_time_t(now);
                    auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;

                    char time_buf[30];
                    strftime(time_buf, sizeof(time_buf), "%Y-%m-%d %H:%M:%S", localtime(&now_t));

                    // 拼接成：2025-05-29 17:30:45.123
                    std::stringstream ss;
                    ss << time_buf << "." << std::setw(3) << std::setfill('0') << milliseconds.count();
                    std::string full_time = ss.str();

                    // ===================== 写入文件 =====================
                    outfile << full_time 
                            << " INFO [Frame " << g_frame_count << "] : ";
                    
                    for (int i = 0; i < 13; i++)
                    {
                        outfile << std::hex << std::uppercase 
                                << std::setw(2) << std::setfill('0')
                                << (int)buffer[i] << " ";
                    }
                    outfile << std::dec << std::endl;
                    outfile.flush();

                    // ===================== 终端打印 =====================
                    std::cout << "[" << full_time << "] "
                              << "Valid Frame " << g_frame_count << " -> saved to log" << std::endl;

                    // 移除已处理的正确帧
                    memmove(buffer, buffer + 13, buffer_pos - 13);
                    buffer_pos -= 13;
                }
                else
                {
                    memmove(buffer, buffer + 1, buffer_pos - 1);
                    buffer_pos -= 1;
                }
            }
        }
        else
        {
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
    }
}


// Keyboard input thread: Press 1/2/3/4 + Enter to execute
void inputThread() {
    char cmd;
    while (true) {
        std::cout << "\nEnter command (1=Start Measure, 2=Stop Measure, 3=Laser ON, 4=Laser OFF, Ctrl+C=Exit): ";
        std::cin >> cmd;

        if (cmd == '1') {
            if (g_is_running) {
                std::cout << "Measurement is already running, no need to start again." << std::endl;
                continue;
            }

            std::cout << "\n========================================" << std::endl;
            std::cout << "Pressed 1 + Enter -> Start continuous measurement" << std::endl;
            std::cout << "========================================" << std::endl;

            g_outfile.open("load.txt", std::ios::out | std::ios::app);
            if (!g_outfile.is_open()) {
                std::cerr << "Error: Failed to open load.txt" << std::endl;
                continue;
            }

            sendContinuousMeasurePacket(g_serial_fd);
            g_is_running = true;
            g_frame_count = 0;

            std::thread(readAndWriteContinuous, g_serial_fd, std::ref(g_outfile)).detach();
        }
        else if (cmd == '2') {
            if (!g_is_running) {
                std::cout << "Measurement is not running, no need to stop." << std::endl;
                continue;
            }

            std::cout << "\n========================================" << std::endl;
            std::cout << "Pressed 2 + Enter -> Stop continuous measurement" << std::endl;
            std::cout << "========================================" << std::endl;

            g_is_running = false;
            sendStopContinuousPacket(g_serial_fd);

            if (g_outfile.is_open())
                g_outfile.close();

            std::cout << "Measurement stopped. You can press 1 to start again." << std::endl;
        }
        else if (cmd == '3') {
            std::cout << "\n========================================" << std::endl;
            std::cout << "Pressed 3 + Enter -> Turn Laser ON" << std::endl;
            std::cout << "========================================" << std::endl;
            sendLaserOnPacket(g_serial_fd);
            std::cout << "Laser ON command sent successfully!" << std::endl;
        }
        else if (cmd == '4') {
            std::cout << "\n========================================" << std::endl;
            std::cout << "Pressed 4 + Enter -> Turn Laser OFF" << std::endl;
            std::cout << "========================================" << std::endl;
            sendLaserOffPacket(g_serial_fd);
            std::cout << "Laser OFF command sent successfully!" << std::endl;
        }
        else if (cmd == '5') {
            if (g_is_running) {
                cout << "Already running, stop first (press 2)" << endl;
                continue;
            }

            cout << "\n========================================" << endl;
            cout << "Pressed 5 + Enter -> Loop Single Measure" << endl;
            cout << "========================================" << endl;

            g_outfile.open("load.txt", ios::out | ios::app);
            if (!g_outfile.is_open()) {
                cerr << "Error: open load.txt failed" << endl;
                continue;
            }

            g_is_running = true;

            std::thread(loopSingleMeasure, g_serial_fd, std::ref(g_outfile)).detach();
        }
                // ==================== 新增 6 / 7 双机同步测量 ====================
        else if (cmd == '6') {
            if (g_dual_running || g_is_running) {
                cout << "Already running! Press 7 to stop first." << endl;
                continue;
            }

            cout << "\n========================================" << endl;
            cout << "Pressed 6 → 双测距仪同步开始测量（1秒/次）" << endl;
            cout << "========================================" << endl;

                // ? 正确：初始化两个串口（包含波特率、参数配置）
            int fd1 = initSerialPort(SERIAL_PORT1);
            int fd2 = initSerialPort(SERIAL_PORT2);
            // 打开两个串口
            // int fd1 = open(SERIAL_PORT1, O_RDWR | O_NOCTTY);
            // int fd2 = open(SERIAL_PORT2, O_RDWR | O_NOCTTY);
            if (fd1 == -1 || fd2 == -1) {
                cerr << "Error: 打开串口失败" << endl;
                if (fd1 != -1) close(fd1);
                if (fd2 != -1) close(fd2);
                continue;
            }

            g_dual_running = true;
            // 启动双机同步任务（1000ms = 1秒）
            thread(dualMeasureTask, fd1, fd2, 5000).detach();
        }
        else if (cmd == '7') {
            if (!g_dual_running) {
                cout << "双机未运行" << endl;
                continue;
            }

            cout << "\n========================================" << endl;
            cout << "Pressed 7 → 双测距仪同步停止测量" << endl;
            cout << "========================================" << endl;

            g_dual_running = false;
            this_thread::sleep_for(chrono::milliseconds(300));
            cout << "双机已停止" << endl;
        }
        else {
            std::cout << "Invalid command! Please enter 1 / 2 / 3 / 4 / 6 /7" << std::endl;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
}

// 后台解析线程（兼容毫秒级时间戳）
void parseLogThread() {
    ifstream log_file("load.txt");
    ofstream result_file("result.txt", ios::app);

    if (!log_file) {
        cerr << "parseLogThread: Error -> cannot open load.txt" << endl;
        return;
    }

    log_file.seekg(0, ios::end);
    cout << "parseLogThread: Started -> Only parse NEW data" << endl;

    string line;
    while (true) {
        bool has_new_data = false;
        log_file.clear();

        while (getline(log_file, line)) {
            has_new_data = true;

            if (line.find("INFO [Frame ") != string::npos) 
            {
                istringstream iss(line);
                string date, time_with_ms, info, frame_part, frame_num, colon;
                
                // 直接读取：日期 + 带毫秒的时间
                iss >> date >> time_with_ms >> info >> frame_part >> frame_num >> colon;
                string full_frame = frame_part + " " + frame_num;

                unsigned char buf[13] = {0};
                int idx = 0;
                string hex;

                while (iss >> hex && idx < 13) {
                    try {
                        buf[idx++] = stoul(hex, nullptr, 16);
                    } catch (...) {
                        continue;
                    }
                }

                if (idx == 13 && buf[0] == 0xAA && buf[3] == 0x22) {
                    int dist_mm = (buf[6] << 24) | (buf[7] << 16) | (buf[8] << 8) | buf[9];
                    double dist_m = dist_mm / 1000.0;

                    // 输出带毫秒的结果
                    result_file << date << " " << time_with_ms << " " << info << " " << full_frame
                                << " Distance: " << dist_mm << " mm (" 
                                << fixed << setprecision(3) << dist_m << " m)" << endl;
                    result_file.flush();

                    cout << date << " " << time_with_ms << " " << full_frame
                         << " Parsed OK: " << dist_mm << " mm → " 
                         << fixed << setprecision(3) << dist_m << " m" << endl;
                }
            }
        }

        if (g_parse_exit_flag && !has_new_data) {
            g_parse_completed = true;
            break;
        }

        this_thread::sleep_for(chrono::milliseconds(80));
    }

    result_file.close();
    log_file.close();
    cout << "parseLogThread: All data parsed -> Exit" << endl;
}

// 双设备解析线程：解析 load1.txt → result1.txt
void parseLogThread1() {
    ifstream log_file("load1.txt");
    ofstream result_file("result1.txt", ios::app);

    if (!log_file) {
        cerr << "parseLogThread1: Error -> cannot open load1.txt" << endl;
        return;
    }

    log_file.seekg(0, ios::end);
    cout << "parseLogThread1: Started -> Only parse NEW data" << endl;

    string line;
    while (true) {
        bool has_new_data = false;
        log_file.clear();

        while (getline(log_file, line)) {
            has_new_data = true;

            if (line.find("INFO [Frame ") != string::npos) {
                istringstream iss(line);
                string date, time_with_ms, info, frame_part, frame_num, colon;

                iss >> date >> time_with_ms >> info >> frame_part >> frame_num >> colon;
                string full_frame = frame_part + " " + frame_num;

                unsigned char buf[13] = {0};
                int idx = 0;
                string hex;

                while (iss >> hex && idx < 13) {
                    try {
                        buf[idx++] = stoul(hex, nullptr, 16);
                    } catch (...) {
                        continue;
                    }
                }

                if (idx == 13 && buf[0] == 0xAA && buf[3] == 0x22) {
                    int dist_mm = (buf[6] << 24) | (buf[7] << 16) | (buf[8] << 8) | buf[9];
                    double dist_m = dist_mm / 1000.0;

                    result_file << date << " " << time_with_ms << " INFO " << full_frame
                                << " Distance: " << dist_mm << " mm (" 
                                << fixed << setprecision(3) << dist_m << " m)" << endl;
                    result_file.flush();

                    // cout << "[设备1] " << date << " " << time_with_ms << " " << full_frame
                    //      << " Parsed OK: " << dist_mm << " mm → " 
                    //      << fixed << setprecision(3) << dist_m << " m" << endl;
                }
            }
        }

        if (g_parse_exit_flag && !has_new_data) {
            g_parse_completed = true;
            break;
        }
        this_thread::sleep_for(chrono::milliseconds(80));
    }

    result_file.close();
    log_file.close();
    cout << "parseLogThread1: Exit" << endl;
}

// 双设备解析线程：解析 load2.txt → result2.txt
void parseLogThread2() {
    ifstream log_file("load2.txt");
    ofstream result_file("result2.txt", ios::app);

    if (!log_file) {
        cerr << "parseLogThread2: Error -> cannot open load2.txt" << endl;
        return;
    }

    log_file.seekg(0, ios::end);
    cout << "parseLogThread2: Started -> Only parse NEW data" << endl;

    string line;
    while (true) {
        bool has_new_data = false;
        log_file.clear();

        while (getline(log_file, line)) {
            has_new_data = true;

            if (line.find("INFO [Frame ") != string::npos) {
                istringstream iss(line);
                string date, time_with_ms, info, frame_part, frame_num, colon;

                iss >> date >> time_with_ms >> info >> frame_part >> frame_num >> colon;
                string full_frame = frame_part + " " + frame_num;

                unsigned char buf[13] = {0};
                int idx = 0;
                string hex;

                while (iss >> hex && idx < 13) {
                    try {
                        buf[idx++] = stoul(hex, nullptr, 16);
                    } catch (...) {
                        continue;
                    }
                }

                if (idx == 13 && buf[0] == 0xAA && buf[3] == 0x22) {
                    int dist_mm = (buf[6] << 24) | (buf[7] << 16) | (buf[8] << 8) | buf[9];
                    double dist_m = dist_mm / 1000.0;

                    result_file << date << " " << time_with_ms << " INFO " << full_frame
                                << " Distance: " << dist_mm << " mm (" 
                                << fixed << setprecision(3) << dist_m << " m)" << endl;
                    result_file.flush();

                    // cout << "[设备2] " << date << " " << time_with_ms << " " << full_frame
                    //      << " Parsed OK: " << dist_mm << " mm → " 
                    //      << fixed << setprecision(3) << dist_m << " m" << endl;
                }
            }
        }

        if (g_parse_exit_flag && !has_new_data) {
            g_parse_completed = true;
            break;
        }
        this_thread::sleep_for(chrono::milliseconds(80));
    }

    result_file.close();
    log_file.close();
    cout << "parseLogThread2: Exit" << endl;
}

int main() {
    // Register Ctrl+C signal handler
    signal(SIGINT, handleSignal);

    // 启动后台解析线程
    thread parse_thread(parseLogThread);
    thread parse_thread1(parseLogThread1);
    thread parse_thread2(parseLogThread2);
    parse_thread.detach();

    parse_thread1.detach();   // 加上这行
    parse_thread2.detach();   // 加上这行

    // Grant permission and initialize serial port
    if (!grantSerialPortPermission()) return 1;
    g_serial_fd = initSerialPort(SERIAL_PORT1);
    if (g_serial_fd == -1) return 1;

    // Power-on delay
    std::cout << "\n=== Step 1: Sensor power-up delay (" << POWER_ON_DELAY_MS << "ms) ===" << std::endl;
    std::this_thread::sleep_for(std::chrono::milliseconds(POWER_ON_DELAY_MS));

    // Auto send 0x55 for baud rate matching
    std::cout << "\n=== Step 2: Auto send 0x55 for baud rate matching ===" << std::endl;
    unsigned char baud_packet[] = {0x55};
    write(g_serial_fd, baud_packet, sizeof(baud_packet));
    std::cout << "0x55 baud rate match command sent successfully" << std::endl;
    std::this_thread::sleep_for(std::chrono::milliseconds(500));

    // System ready menu
    std::cout << "\n========================================" << std::endl;
    std::cout << "System initialization completed!" << std::endl;
    std::cout << "Press 1 + Enter -> Start continuous measurement" << std::endl;
    std::cout << "Press 2 + Enter -> Stop continuous measurement" << std::endl;
    std::cout << "Press 3 + Enter -> Laser ON" << std::endl;
    std::cout << "Press 4 + Enter -> Laser OFF" << std::endl;
    std::cout << "Press 6 + Enter -> 双测距仪同步测量" << std::endl;
    std::cout << "Press 7 + Enter -> 双测距仪停止测量" << std::endl;
    std::cout << "========================================" << std::endl;

    // Start input command loop
    inputThread();

    // Cleanup resources
    if (g_outfile.is_open()) g_outfile.close();
    close(g_serial_fd);
    return 0;
}


// #include <iostream>           // 一组两个测距仪 已测试，有一点点误差   g++ laser.cpp -o laser -std=c++11 -pthread
// #include <fcntl.h>
// #include <termios.h>
// #include <unistd.h>
// #include <cstring>
// #include <iomanip>
// #include <chrono>
// #include <thread>
// #include <cstdlib>
// #include <errno.h>
// #include <fstream>
// #include <sstream>
// #include <string>
// #include <ctime>
// #include <signal.h>
// #include <atomic> 
// #include <iomanip> 

// using namespace std; 

// // 核心参数
// // const char* SERIAL_PORT = "/dev/ttyS1";
// const int BAUDRATE = B115200;
// const int BUFFER_SIZE = 1024;
// const int POWER_ON_DELAY_MS = 150;
// const int READ_TIMEOUT_MS = 4000;

// // ===================== 双测距仪新增配置 =====================
// const char* SERIAL_PORT1 = "/dev/ttyS1";   // 测距仪1端口
// const char* SERIAL_PORT2 = "/dev/ttyS2";   // 测距仪2端口
// atomic<bool> g_dual_running{false};        // 双机同步运行标志
// // ===========================================================

// atomic<bool> g_parse_exit_flag{false};
// atomic<bool> g_parse_completed{false};

// // 全局句柄 & 状态
// static int g_serial_fd = -1;
// static std::ofstream g_outfile;
// static bool g_is_running = false;
// static int g_frame_count = 0;

// // 信号处理：Ctrl+C 优雅退出
// void handleSignal(int sig);

// // 串口赋权
// bool grantSerialPortPermission() {
//     std::cout << "=== Step 0: Grant serial port permission ===" << std::endl;

//     // 给两个口都赋权
//     std::string chmod_cmd1 = "chmod 666 " + std::string(SERIAL_PORT1);
//     std::string chmod_cmd2 = "chmod 666 " + std::string(SERIAL_PORT2);
//     system(chmod_cmd1.c_str());
//     system(chmod_cmd2.c_str());

//     std::cout << "Success: Permission granted to both ports" << std::endl;
//     return true;
// }
// // 初始化串口
// int initSerialPort(const char* port) {
//     int fd = open(port, O_RDWR | O_NOCTTY);
//     if (fd == -1) {
//         std::cerr << "Error: Failed to open " << port << std::endl;
//         return -1;
//     }

//     struct termios tty;
//     memset(&tty, 0, sizeof(tty));
//     if (tcgetattr(fd, &tty) != 0) {
//         std::cerr << "Error: Get serial attr failed" << std::endl;
//         close(fd);
//         return -1;
//     }

//     cfsetospeed(&tty, BAUDRATE);
//     cfsetispeed(&tty, BAUDRATE);
//     tty.c_cflag &= ~PARENB;
//     tty.c_cflag &= ~CSTOPB;
//     tty.c_cflag &= ~CSIZE;
//     tty.c_cflag |= CS8;
//     tty.c_cflag &= ~CRTSCTS;

//     tty.c_cflag |= CREAD | CLOCAL;

//     tty.c_lflag = 0;
//     tty.c_oflag = 0;
//     tty.c_iflag = 0;

//     tty.c_cc[VTIME] = 0;
//     tty.c_cc[VMIN] = 0;

//     if (tcsetattr(fd, TCSANOW, &tty) != 0) {
//         std::cerr << "Error: Set serial attr failed" << std::endl;
//         close(fd);
//         return -1;
//     }
//     tcflush(fd, TCIOFLUSH);

//     std::cout << "Success: Serial port initialized: " << port << endl;
//     return fd;
// }

// // 计算校验和（按你模组协议，不包含帧头 0xAA）
// static unsigned char calculateChecksum(const unsigned char* packet, int length) {
//     unsigned char sum = 0;
//     // 校验和计算：从第1字节开始到倒数第2字节结束
//     for (int i = 1; i < length - 1; ++i) {
//         sum += packet[i];
//     }
//     return sum;
// }

// // 发送连续测量报文
// bool sendContinuousMeasurePacket(int fd) {
//     unsigned char measure_packet[] = {0xAA, 0x00, 0x00, 0x20, 0x00, 0x01, 0x00, 0x04, 0x25};

//     std::cout << "\n[Sending Continuous Measure Packet] (" << sizeof(measure_packet) << " bytes): ";
//     for (int i = 0; i < sizeof(measure_packet); i++) {
//         std::cout << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << (int)measure_packet[i] << " ";
//     }
//     std::cout << std::dec << std::endl;

//     int bytes_written = write(fd, measure_packet, sizeof(measure_packet));
//     if (bytes_written != sizeof(measure_packet)) {
//         std::cerr << "Error: Send failed (" << bytes_written << "/" << sizeof(measure_packet) << " bytes)" << std::endl;
//         return false;
//     }
//     return true;
// }

// // 发送停止报文 0X58 (大写X)
// bool sendStopContinuousPacket(int fd) {
//     unsigned char stop_packet[] = {0X58};

//     std::cout << "\n[Sending Stop Continuous Packet] (" << sizeof(stop_packet) << " bytes): ";
//     for (int i = 0; i < sizeof(stop_packet); i++) {
//         std::cout << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << (int)stop_packet[i] << " ";
//     }
//     std::cout << std::dec << std::endl;

//     int bytes_written = write(fd, stop_packet, sizeof(stop_packet));
//     if (bytes_written != sizeof(stop_packet)) {
//         std::cerr << "Error: Send stop failed (" << bytes_written << "/" << sizeof(stop_packet) << " bytes)" << std::endl;
//         return false;
//     }
//     return true;
// }

// // 发送单次测量指令（非连续模式）
// bool sendSingleMeasurePacket(int fd) {
//     //  (单次触发测量)
//     unsigned char single_packet[9] = {0xAA, 0x00, 0x00, 0x20, 0x00, 0x01, 0x00, 0x02, 0x23};
//     single_packet[8] = calculateChecksum(single_packet, sizeof(single_packet));

//     std::cout << "\n[Sending Single Measure Packet] (" << sizeof(single_packet) << " bytes): ";
//     for (int i = 0; i < sizeof(single_packet); i++) {
//         std::cout << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << (int)single_packet[i] << " ";
//     }
//     std::cout << std::dec << std::endl;

//     int bytes_written = write(fd, single_packet, sizeof(single_packet));
//     if (bytes_written != sizeof(single_packet)) {
//         std::cerr << "Error: Send single measure failed" << endl;
//         return false;
//     }
//     return true;
// }

// // 发送 开启激光 指令（对应文档 0xZZ=0x01）
// bool sendLaserOnPacket(int fd) {
//     // 按文档格式构造：Head(0xAA) RW/Addr(0x00) Register(0x01BE) PayloadCount(0x0001) Payload(0x00, 0x01)
//     unsigned char laser_on_packet[9] = {0xAA, 0x00, 0x01, 0xBE, 0x00, 0x01, 0x00, 0x01, 0x00};
//     // 计算并填充校验和
//     laser_on_packet[8] = calculateChecksum(laser_on_packet, sizeof(laser_on_packet));

//     std::cout << "\n[Sending Laser On Packet] (" << sizeof(laser_on_packet) << " bytes): ";
//     for (int i = 0; i < sizeof(laser_on_packet); i++) {
//         std::cout << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << (int)laser_on_packet[i] << " ";
//     }
//     std::cout << std::dec << std::endl;

//     int bytes_written = write(fd, laser_on_packet, sizeof(laser_on_packet));
//     if (bytes_written != sizeof(laser_on_packet)) {
//         std::cerr << "Error: Send laser on failed (" << bytes_written << "/" << sizeof(laser_on_packet) << " bytes)" << std::endl;
//         return false;
//     }
//     return true;
// }

// // 发送 关闭激光 指令（对应文档 0xZZ=0x00）
// bool sendLaserOffPacket(int fd) {
//     // 按文档格式构造：Head(0xAA) RW/Addr(0x00) Register(0x01BE) PayloadCount(0x0001) Payload(0x00, 0x00)
//     unsigned char laser_off_packet[9] = {0xAA, 0x00, 0x01, 0xBE, 0x00, 0x01, 0x00, 0x00, 0x00};
//     // 计算并填充校验和
//     laser_off_packet[8] = calculateChecksum(laser_off_packet, sizeof(laser_off_packet));

//     std::cout << "\n[Sending Laser Off Packet] (" << sizeof(laser_off_packet) << " bytes): ";
//     for (int i = 0; i < sizeof(laser_off_packet); i++) {
//         std::cout << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << (int)laser_off_packet[i] << " ";
//     }
//     std::cout << std::dec << std::endl;

//     int bytes_written = write(fd, laser_off_packet, sizeof(laser_off_packet));
//     if (bytes_written != sizeof(laser_off_packet)) {
//         std::cerr << "Error: Send laser off failed (" << bytes_written << "/" << sizeof(laser_off_packet) << " bytes)" << std::endl;
//         return false;
//     }
//     return true;
// }

// void handleSignal(int sig) {
//     cout << "\n>>> Ctrl+C Pressed <<<" << endl;
//     cout << "Waiting for parsing thread to finish all new data..." << endl;

//     // 停止测量
//     g_is_running = false;
//     sendStopContinuousPacket(g_serial_fd);
//     this_thread::sleep_for(chrono::milliseconds(200));

//     // 通知解析线程退出
//     g_parse_exit_flag = true;

//     // 等待解析完成
//     while (!g_parse_completed) {
//         this_thread::sleep_for(chrono::milliseconds(50));
//     }

//     // 关闭资源
//     if (g_outfile.is_open()) g_outfile.close();
//     if (g_serial_fd != -1) close(g_serial_fd);

//     cout << "All resources closed. Program exit safely." << endl;
//     exit(0);
// }

// // ###########################################################################
// // 循环单次测量线程（严格固定周期版）
// // 周期时间 直接在这里修改！单位：毫秒
// // 例如：3000 = 3秒一次  ｜ 1000=1秒 ｜ 500=0.5秒
// #define FIXED_LOOP_INTERVAL 1000
// // ###########################################################################

// // 单次模式读取有效帧并写入日志（带毫秒级时间戳+帧序号）
// void loopSingleMeasure(int fd, std::ofstream& outfile) {
//     unsigned char buffer[BUFFER_SIZE];
//     int buffer_pos = 0;
//     int local_frame_count = 0;

//     auto next_run_time = std::chrono::steady_clock::now();

//     while (g_is_running) {
//         sendSingleMeasurePacket(fd);

//         auto timeout_end = std::chrono::steady_clock::now() + std::chrono::milliseconds(FIXED_LOOP_INTERVAL);
//         bool frame_received = false;

//         while (std::chrono::steady_clock::now() < timeout_end && g_is_running) {
//             int bytes_read = read(fd, buffer + buffer_pos, BUFFER_SIZE - buffer_pos);
//             if (bytes_read > 0) {
//                 buffer_pos += bytes_read;

//                 while (buffer_pos >= 13 && g_is_running && !frame_received) {
//                     if (buffer[0] == 0xAA && buffer[3] == 0x22) {
//                         local_frame_count++;

//                         auto now = std::chrono::system_clock::now();
//                         std::time_t now_t = std::chrono::system_clock::to_time_t(now);
//                         auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;

//                         char time_buf[30];
//                         strftime(time_buf, sizeof(time_buf), "%Y-%m-%d %H:%M:%S", localtime(&now_t));
//                         std::stringstream ss;
//                         ss << time_buf << "." << std::setw(3) << std::setfill('0') << ms.count();
//                         std::string full_time = ss.str();

//                         outfile << full_time
//                                 << " INFO [Frame " << local_frame_count << "] : ";
//                         for (int i = 0; i < 13; i++) {
//                             outfile << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << (int)buffer[i] << " ";
//                         }
//                         outfile << std::dec << endl;
//                         outfile.flush();

//                         cout << "[" << full_time << "] Single Frame " << local_frame_count << " -> saved" << endl;

//                         memmove(buffer, buffer + 13, buffer_pos - 13);
//                         buffer_pos -= 13;
//                         frame_received = true;
//                     } else {
//                         memmove(buffer, buffer + 1, buffer_pos - 1);
//                         buffer_pos -= 1;
//                     }
//                 }
//             } else {
//                 usleep(200);
//             }
//         }
//     }

//     cout << "loopSingleMeasure thread exit" << endl;
// }

// // 双机同步严格定时单次测量（同时发指令）
// void dualMeasureTask(int fd1, int fd2, int interval_ms) {
//     int local_frame1 = 0;
//     int local_frame2 = 0;

//     unsigned char buf1[BUFFER_SIZE] = {0};
//     unsigned char buf2[BUFFER_SIZE] = {0};
//     int pos1 = 0, pos2 = 0;

//     ofstream out1("load1.txt", ios::app);
//     ofstream out2("load2.txt", ios::app);

//     while (g_dual_running) {
//         auto start = chrono::steady_clock::now();

//         // ========================== 【真正同时发送测量指令】 ==========================
//         sendSingleMeasurePacket(fd1);
//         sendSingleMeasurePacket(fd2);
//         // ==============================================================================

//         bool recv1 = false, recv2 = false;
//         auto wait_end = start + chrono::milliseconds(interval_ms);

//         while (chrono::steady_clock::now() < wait_end && g_dual_running) {
//             // 读设备1
//             int r1 = read(fd1, buf1 + pos1, BUFFER_SIZE - pos1);
//             if (r1 > 0) {
//                 pos1 += r1;
//                 while (pos1 >= 13 && !recv1) {
//                     if (buf1[0] == 0xAA && buf1[3] == 0x22) {
//                         local_frame1++;
//                         auto now = chrono::system_clock::now();
//                         time_t t = chrono::system_clock::to_time_t(now);
//                         auto ms = chrono::duration_cast<chrono::milliseconds>(now.time_since_epoch()) % 1000;
//                         char tb[30]; strftime(tb, sizeof(tb), "%Y-%m-%d %H:%M:%S", localtime(&t));
//                         stringstream ss; ss << tb << "." << setw(3) << setfill('0') << ms.count();
//                         out1 << ss.str() << " INFO [Frame " << local_frame1 << "] : ";
//                         for (int i=0;i<13;i++) out1 << hex << uppercase << setw(2) << setfill('0') << (int)buf1[i] << " ";
//                         out1 << dec << endl; out1.flush();
//                         memmove(buf1, buf1+13, pos1-13); pos1-=13; recv1 = true;
//                     } else { memmove(buf1, buf1+1, pos1-1); pos1--; }
//                 }
//             }

//             // 读设备2
//             int r2 = read(fd2, buf2 + pos2, BUFFER_SIZE - pos2);
//             if (r2 > 0) {
//                 pos2 += r2;
//                 while (pos2 >= 13 && !recv2) {
//                     if (buf2[0] == 0xAA && buf2[3] == 0x22) {
//                         local_frame2++;
//                         auto now = chrono::system_clock::now();
//                         time_t t = chrono::system_clock::to_time_t(now);
//                         auto ms = chrono::duration_cast<chrono::milliseconds>(now.time_since_epoch()) % 1000;
//                         char tb[30]; strftime(tb, sizeof(tb), "%Y-%m-%d %H:%M:%S", localtime(&t));
//                         stringstream ss; ss << tb << "." << setw(3) << setfill('0') << ms.count();
//                         out2 << ss.str() << " INFO [Frame " << local_frame2 << "] : ";
//                         for (int i=0;i<13;i++) out2 << hex << uppercase << setw(2) << setfill('0') << (int)buf2[i] << " ";
//                         out2 << dec << endl; out2.flush();
//                         memmove(buf2, buf2+13, pos2-13); pos2-=13; recv2 = true;
//                     } else { memmove(buf2, buf2+1, pos2-1); pos2--; }
//                 }
//             }

//             usleep(200);
//         }
//     }

//     out1.close();
//     out2.close();
//     cout << "Dual measure task stopped" << endl;
// }

// // 连续模式读取有效帧并写入日志（带毫秒级时间戳+帧序号）
// void readAndWriteContinuous(int fd, std::ofstream& outfile)
// {
//     unsigned char buffer[BUFFER_SIZE];
//     int buffer_pos = 0;
//     auto start_time = std::chrono::steady_clock::now();

//     while (g_is_running)
//     {
//         auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
//             std::chrono::steady_clock::now() - start_time).count();

//         if (elapsed > READ_TIMEOUT_MS)
//         {
//             std::cerr << "Warning: No valid data received for " << READ_TIMEOUT_MS << "ms" << std::endl;
//             start_time = std::chrono::steady_clock::now();
//         }

//         int bytes_read = read(fd, buffer + buffer_pos, BUFFER_SIZE - buffer_pos);
//         if (bytes_read > 0)
//         {
//             buffer_pos += bytes_read;
//             start_time = std::chrono::steady_clock::now();

//             // 循环解析完整13字节帧
//             while (buffer_pos >= 13 && g_is_running)
//             {
//                 // 正确帧：帧头AA + 功能码22
//                 if (buffer[0] == 0xAA && buffer[3] == 0x22)
//                 {
//                     g_frame_count++;

//                     // ===================== 毫秒级时间戳 =====================
//                     auto now = std::chrono::system_clock::now();
//                     std::time_t now_t = std::chrono::system_clock::to_time_t(now);
//                     auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;

//                     char time_buf[30];
//                     strftime(time_buf, sizeof(time_buf), "%Y-%m-%d %H:%M:%S", localtime(&now_t));

//                     // 拼接成：2025-05-29 17:30:45.123
//                     std::stringstream ss;
//                     ss << time_buf << "." << std::setw(3) << std::setfill('0') << milliseconds.count();
//                     std::string full_time = ss.str();

//                     // ===================== 写入文件 =====================
//                     outfile << full_time 
//                             << " INFO [Frame " << g_frame_count << "] : ";
                    
//                     for (int i = 0; i < 13; i++)
//                     {
//                         outfile << std::hex << std::uppercase 
//                                 << std::setw(2) << std::setfill('0')
//                                 << (int)buffer[i] << " ";
//                     }
//                     outfile << std::dec << std::endl;
//                     outfile.flush();

//                     // ===================== 终端打印 =====================
//                     std::cout << "[" << full_time << "] "
//                               << "Valid Frame " << g_frame_count << " -> saved to log" << std::endl;

//                     // 移除已处理的正确帧
//                     memmove(buffer, buffer + 13, buffer_pos - 13);
//                     buffer_pos -= 13;
//                 }
//                 else
//                 {
//                     memmove(buffer, buffer + 1, buffer_pos - 1);
//                     buffer_pos -= 1;
//                 }
//             }
//         }
//         else
//         {
//             std::this_thread::sleep_for(std::chrono::microseconds(200));
//         }
//     }
// }


// // Keyboard input thread: Press 1/2/3/4 + Enter to execute
// void inputThread() {
//     char cmd;
//     while (true) {
//         std::cout << "\nEnter command (1=Start Measure, 2=Stop Measure, 3=Laser ON, 4=Laser OFF, Ctrl+C=Exit): ";
//         std::cin >> cmd;

//         if (cmd == '1') {
//             if (g_is_running) {
//                 std::cout << "Measurement is already running, no need to start again." << std::endl;
//                 continue;
//             }

//             std::cout << "\n========================================" << std::endl;
//             std::cout << "Pressed 1 + Enter -> Start continuous measurement" << std::endl;
//             std::cout << "========================================" << std::endl;

//             g_outfile.open("load.txt", std::ios::out | std::ios::app);
//             if (!g_outfile.is_open()) {
//                 std::cerr << "Error: Failed to open load.txt" << std::endl;
//                 continue;
//             }

//             sendContinuousMeasurePacket(g_serial_fd);
//             g_is_running = true;
//             g_frame_count = 0;

//             std::thread(readAndWriteContinuous, g_serial_fd, std::ref(g_outfile)).detach();
//         }
//         else if (cmd == '2') {
//             if (!g_is_running) {
//                 std::cout << "Measurement is not running, no need to stop." << std::endl;
//                 continue;
//             }

//             std::cout << "\n========================================" << std::endl;
//             std::cout << "Pressed 2 + Enter -> Stop continuous measurement" << std::endl;
//             std::cout << "========================================" << std::endl;

//             g_is_running = false;
//             sendStopContinuousPacket(g_serial_fd);

//             if (g_outfile.is_open())
//                 g_outfile.close();

//             std::cout << "Measurement stopped. You can press 1 to start again." << std::endl;
//         }
//         else if (cmd == '3') {
//             std::cout << "\n========================================" << std::endl;
//             std::cout << "Pressed 3 + Enter -> Turn Laser ON" << std::endl;
//             std::cout << "========================================" << std::endl;
//             sendLaserOnPacket(g_serial_fd);
//             std::cout << "Laser ON command sent successfully!" << std::endl;
//         }
//         else if (cmd == '4') {
//             std::cout << "\n========================================" << std::endl;
//             std::cout << "Pressed 4 + Enter -> Turn Laser OFF" << std::endl;
//             std::cout << "========================================" << std::endl;
//             sendLaserOffPacket(g_serial_fd);
//             std::cout << "Laser OFF command sent successfully!" << std::endl;
//         }
//         else if (cmd == '5') {
//             if (g_is_running) {
//                 cout << "Already running, stop first (press 2)" << endl;
//                 continue;
//             }

//             cout << "\n========================================" << endl;
//             cout << "Pressed 5 + Enter -> Loop Single Measure" << endl;
//             cout << "========================================" << endl;

//             g_outfile.open("load.txt", ios::out | ios::app);
//             if (!g_outfile.is_open()) {
//                 cerr << "Error: open load.txt failed" << endl;
//                 continue;
//             }

//             g_is_running = true;

//             std::thread(loopSingleMeasure, g_serial_fd, std::ref(g_outfile)).detach();
//         }
//                 // ==================== 新增 6 / 7 双机同步测量 ====================
//         else if (cmd == '6') {
//             if (g_dual_running || g_is_running) {
//                 cout << "Already running! Press 7 to stop first." << endl;
//                 continue;
//             }

//             cout << "\n========================================" << endl;
//             cout << "Pressed 6 → 双测距仪同步开始测量（1秒/次）" << endl;
//             cout << "========================================" << endl;

//                 // ? 正确：初始化两个串口（包含波特率、参数配置）
//             int fd1 = initSerialPort(SERIAL_PORT1);
//             int fd2 = initSerialPort(SERIAL_PORT2);
//             // 打开两个串口
//             // int fd1 = open(SERIAL_PORT1, O_RDWR | O_NOCTTY);
//             // int fd2 = open(SERIAL_PORT2, O_RDWR | O_NOCTTY);
//             if (fd1 == -1 || fd2 == -1) {
//                 cerr << "Error: 打开串口失败" << endl;
//                 if (fd1 != -1) close(fd1);
//                 if (fd2 != -1) close(fd2);
//                 continue;
//             }

//             g_dual_running = true;
//             // 启动双机同步任务（1000ms = 1秒）
//             thread(dualMeasureTask, fd1, fd2, 1000).detach();
//         }
//         else if (cmd == '7') {
//             if (!g_dual_running) {
//                 cout << "双机未运行" << endl;
//                 continue;
//             }

//             cout << "\n========================================" << endl;
//             cout << "Pressed 7 → 双测距仪同步停止测量" << endl;
//             cout << "========================================" << endl;

//             g_dual_running = false;
//             this_thread::sleep_for(chrono::milliseconds(300));
//             cout << "双机已停止" << endl;
//         }
//         else {
//             std::cout << "Invalid command! Please enter 1 / 2 / 3 / 4 / 6 /7" << std::endl;
//         }
//         std::this_thread::sleep_for(std::chrono::milliseconds(200));
//     }
// }

// // 后台解析线程（兼容毫秒级时间戳）
// void parseLogThread() {
//     ifstream log_file("load.txt");
//     ofstream result_file("result.txt", ios::app);

//     if (!log_file) {
//         cerr << "parseLogThread: Error -> cannot open load.txt" << endl;
//         return;
//     }

//     log_file.seekg(0, ios::end);
//     cout << "parseLogThread: Started -> Only parse NEW data" << endl;

//     string line;
//     while (true) {
//         bool has_new_data = false;
//         log_file.clear();

//         while (getline(log_file, line)) {
//             has_new_data = true;

//             if (line.find("INFO [Frame ") != string::npos) 
//             {
//                 istringstream iss(line);
//                 string date, time_with_ms, info, frame_part, frame_num, colon;
                
//                 // 直接读取：日期 + 带毫秒的时间
//                 iss >> date >> time_with_ms >> info >> frame_part >> frame_num >> colon;
//                 string full_frame = frame_part + " " + frame_num;

//                 unsigned char buf[13] = {0};
//                 int idx = 0;
//                 string hex;

//                 while (iss >> hex && idx < 13) {
//                     try {
//                         buf[idx++] = stoul(hex, nullptr, 16);
//                     } catch (...) {
//                         continue;
//                     }
//                 }

//                 if (idx == 13 && buf[0] == 0xAA && buf[3] == 0x22) {
//                     int dist_mm = (buf[6] << 24) | (buf[7] << 16) | (buf[8] << 8) | buf[9];
//                     double dist_m = dist_mm / 1000.0;

//                     // 输出带毫秒的结果
//                     result_file << date << " " << time_with_ms << " " << info << " " << full_frame
//                                 << " Distance: " << dist_mm << " mm (" 
//                                 << fixed << setprecision(3) << dist_m << " m)" << endl;
//                     result_file.flush();

//                     cout << date << " " << time_with_ms << " " << full_frame
//                          << " Parsed OK: " << dist_mm << " mm → " 
//                          << fixed << setprecision(3) << dist_m << " m" << endl;
//                 }
//             }
//         }

//         if (g_parse_exit_flag && !has_new_data) {
//             g_parse_completed = true;
//             break;
//         }

//         this_thread::sleep_for(chrono::milliseconds(80));
//     }

//     result_file.close();
//     log_file.close();
//     cout << "parseLogThread: All data parsed -> Exit" << endl;
// }

// // 双设备解析线程：解析 load1.txt → result1.txt
// void parseLogThread1() {
//     ifstream log_file("load1.txt");
//     ofstream result_file("result1.txt", ios::app);

//     if (!log_file) {
//         cerr << "parseLogThread1: Error -> cannot open load1.txt" << endl;
//         return;
//     }

//     log_file.seekg(0, ios::end);
//     cout << "parseLogThread1: Started -> Only parse NEW data" << endl;

//     string line;
//     while (true) {
//         bool has_new_data = false;
//         log_file.clear();

//         while (getline(log_file, line)) {
//             has_new_data = true;

//             if (line.find("INFO [Frame ") != string::npos) {
//                 istringstream iss(line);
//                 string date, time_with_ms, info, frame_part, frame_num, colon;

//                 iss >> date >> time_with_ms >> info >> frame_part >> frame_num >> colon;
//                 string full_frame = frame_part + " " + frame_num;

//                 unsigned char buf[13] = {0};
//                 int idx = 0;
//                 string hex;

//                 while (iss >> hex && idx < 13) {
//                     try {
//                         buf[idx++] = stoul(hex, nullptr, 16);
//                     } catch (...) {
//                         continue;
//                     }
//                 }

//                 if (idx == 13 && buf[0] == 0xAA && buf[3] == 0x22) {
//                     int dist_mm = (buf[6] << 24) | (buf[7] << 16) | (buf[8] << 8) | buf[9];
//                     double dist_m = dist_mm / 1000.0;

//                     result_file << date << " " << time_with_ms << " INFO " << full_frame
//                                 << " Distance: " << dist_mm << " mm (" 
//                                 << fixed << setprecision(3) << dist_m << " m)" << endl;
//                     result_file.flush();

//                     cout << "[设备1] " << date << " " << time_with_ms << " " << full_frame
//                          << " Parsed OK: " << dist_mm << " mm → " 
//                          << fixed << setprecision(3) << dist_m << " m" << endl;
//                 }
//             }
//         }

//         if (g_parse_exit_flag && !has_new_data) {
//             g_parse_completed = true;
//             break;
//         }
//         this_thread::sleep_for(chrono::milliseconds(80));
//     }

//     result_file.close();
//     log_file.close();
//     cout << "parseLogThread1: Exit" << endl;
// }

// // 双设备解析线程：解析 load2.txt → result2.txt
// void parseLogThread2() {
//     ifstream log_file("load2.txt");
//     ofstream result_file("result2.txt", ios::app);

//     if (!log_file) {
//         cerr << "parseLogThread2: Error -> cannot open load2.txt" << endl;
//         return;
//     }

//     log_file.seekg(0, ios::end);
//     cout << "parseLogThread2: Started -> Only parse NEW data" << endl;

//     string line;
//     while (true) {
//         bool has_new_data = false;
//         log_file.clear();

//         while (getline(log_file, line)) {
//             has_new_data = true;

//             if (line.find("INFO [Frame ") != string::npos) {
//                 istringstream iss(line);
//                 string date, time_with_ms, info, frame_part, frame_num, colon;

//                 iss >> date >> time_with_ms >> info >> frame_part >> frame_num >> colon;
//                 string full_frame = frame_part + " " + frame_num;

//                 unsigned char buf[13] = {0};
//                 int idx = 0;
//                 string hex;

//                 while (iss >> hex && idx < 13) {
//                     try {
//                         buf[idx++] = stoul(hex, nullptr, 16);
//                     } catch (...) {
//                         continue;
//                     }
//                 }

//                 if (idx == 13 && buf[0] == 0xAA && buf[3] == 0x22) {
//                     int dist_mm = (buf[6] << 24) | (buf[7] << 16) | (buf[8] << 8) | buf[9];
//                     double dist_m = dist_mm / 1000.0;

//                     result_file << date << " " << time_with_ms << " INFO " << full_frame
//                                 << " Distance: " << dist_mm << " mm (" 
//                                 << fixed << setprecision(3) << dist_m << " m)" << endl;
//                     result_file.flush();

//                     cout << "[设备2] " << date << " " << time_with_ms << " " << full_frame
//                          << " Parsed OK: " << dist_mm << " mm → " 
//                          << fixed << setprecision(3) << dist_m << " m" << endl;
//                 }
//             }
//         }

//         if (g_parse_exit_flag && !has_new_data) {
//             g_parse_completed = true;
//             break;
//         }
//         this_thread::sleep_for(chrono::milliseconds(80));
//     }

//     result_file.close();
//     log_file.close();
//     cout << "parseLogThread2: Exit" << endl;
// }

// int main() {
//     // Register Ctrl+C signal handler
//     signal(SIGINT, handleSignal);

//     // 启动后台解析线程
//     thread parse_thread(parseLogThread);
//     thread parse_thread1(parseLogThread1);
//     thread parse_thread2(parseLogThread2);
//     parse_thread.detach();

//     // Grant permission and initialize serial port
//     if (!grantSerialPortPermission()) return 1;
//     g_serial_fd = initSerialPort(SERIAL_PORT1);
//     if (g_serial_fd == -1) return 1;

//     // Power-on delay
//     std::cout << "\n=== Step 1: Sensor power-up delay (" << POWER_ON_DELAY_MS << "ms) ===" << std::endl;
//     std::this_thread::sleep_for(std::chrono::milliseconds(POWER_ON_DELAY_MS));

//     // Auto send 0x55 for baud rate matching
//     std::cout << "\n=== Step 2: Auto send 0x55 for baud rate matching ===" << std::endl;
//     unsigned char baud_packet[] = {0x55};
//     write(g_serial_fd, baud_packet, sizeof(baud_packet));
//     std::cout << "0x55 baud rate match command sent successfully" << std::endl;
//     std::this_thread::sleep_for(std::chrono::milliseconds(500));

//     // System ready menu
//     std::cout << "\n========================================" << std::endl;
//     std::cout << "System initialization completed!" << std::endl;
//     std::cout << "Press 1 + Enter -> Start continuous measurement" << std::endl;
//     std::cout << "Press 2 + Enter -> Stop continuous measurement" << std::endl;
//     std::cout << "Press 3 + Enter -> Laser ON" << std::endl;
//     std::cout << "Press 4 + Enter -> Laser OFF" << std::endl;
//     std::cout << "Press 6 + Enter -> 双测距仪同步测量" << std::endl;
//     std::cout << "Press 7 + Enter -> 双测距仪停止测量" << std::endl;
//     std::cout << "========================================" << std::endl;

//     // Start input command loop
//     inputThread();

//     // Cleanup resources
//     if (g_outfile.is_open()) g_outfile.close();
//     close(g_serial_fd);
//     return 0;
// }


// #include <iostream>           //单个测距仪连续测量，但是假的单线程 测试过，可以正常运行，显示到毫秒   g++ laser.cpp -o laser -std=c++11 -pthread
// #include <fcntl.h>
// #include <termios.h>
// #include <unistd.h>
// #include <cstring>
// #include <iomanip>
// #include <chrono>
// #include <thread>
// #include <cstdlib>
// #include <errno.h>
// #include <fstream>
// #include <sstream>
// #include <string>
// #include <ctime>
// #include <signal.h>
// #include <atomic> 
// #include <iomanip> 

// using namespace std; 

// // 核心参数
// const char* SERIAL_PORT = "/dev/ttyS1";
// const int BAUDRATE = B115200;
// const int BUFFER_SIZE = 1024;
// const int POWER_ON_DELAY_MS = 150;
// const int READ_TIMEOUT_MS = 4000;

// atomic<bool> g_parse_exit_flag{false};
// atomic<bool> g_parse_completed{false};

// // 全局句柄 & 状态
// static int g_serial_fd = -1;
// static std::ofstream g_outfile;
// static bool g_is_running = false;
// static int g_frame_count = 0;

// // 信号处理：Ctrl+C 优雅退出
// void handleSignal(int sig);

// // 串口赋权
// bool grantSerialPortPermission() {
//     std::cout << "=== Step 0: Grant serial port permission ===" << std::endl;
//     std::string chmod_cmd = "chmod 666 " + std::string(SERIAL_PORT);
//     int ret = system(chmod_cmd.c_str());

//     if (ret == -1) {
//         std::cerr << "Error: Failed to execute chmod command" << std::endl;
//         return false;
//     } else if (WEXITSTATUS(ret) != 0) {
//         std::cerr << "Warning: chmod failed (run program with sudo)" << std::endl;
//         return false;
//     }

//     std::cout << "Success: Permission granted to " << SERIAL_PORT << std::endl;
//     return true;
// }

// // 初始化串口
// int initSerialPort() {
//     int fd = open(SERIAL_PORT, O_RDWR | O_NOCTTY);
//     if (fd == -1) {
//         std::cerr << "Error: Failed to open " << SERIAL_PORT << std::endl;
//         return -1;
//     }

//     struct termios tty;
//     memset(&tty, 0, sizeof(tty));
//     if (tcgetattr(fd, &tty) != 0) {
//         std::cerr << "Error: Get serial attr failed" << std::endl;
//         close(fd);
//         return -1;
//     }

//     cfsetospeed(&tty, BAUDRATE);
//     cfsetispeed(&tty, BAUDRATE);
//     tty.c_cflag &= ~PARENB;
//     tty.c_cflag &= ~CSTOPB;
//     tty.c_cflag &= ~CSIZE;
//     tty.c_cflag |= CS8;
//     tty.c_cflag &= ~CRTSCTS;

//     tty.c_cflag |= CREAD | CLOCAL;

//     tty.c_lflag = 0;
//     tty.c_oflag = 0;
//     tty.c_iflag = 0;

//     tty.c_cc[VTIME] = 0;
//     tty.c_cc[VMIN] = 0;

//     if (tcsetattr(fd, TCSANOW, &tty) != 0) {
//         std::cerr << "Error: Set serial attr failed" << std::endl;
//         close(fd);
//         return -1;
//     }
//     tcflush(fd, TCIOFLUSH);

//     std::cout << "Success: Serial port initialized (115200 8N1)" << std::endl;
//     return fd;
// }

// // 计算校验和（按你模组协议，不包含帧头 0xAA）
// static unsigned char calculateChecksum(const unsigned char* packet, int length) {
//     unsigned char sum = 0;
//     // 校验和计算：从第1字节开始到倒数第2字节结束
//     for (int i = 1; i < length - 1; ++i) {
//         sum += packet[i];
//     }
//     return sum;
// }

// // 发送连续测量报文
// bool sendContinuousMeasurePacket(int fd) {
//     unsigned char measure_packet[] = {0xAA, 0x00, 0x00, 0x20, 0x00, 0x01, 0x00, 0x04, 0x25};

//     std::cout << "\n[Sending Continuous Measure Packet] (" << sizeof(measure_packet) << " bytes): ";
//     for (int i = 0; i < sizeof(measure_packet); i++) {
//         std::cout << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << (int)measure_packet[i] << " ";
//     }
//     std::cout << std::dec << std::endl;

//     int bytes_written = write(fd, measure_packet, sizeof(measure_packet));
//     if (bytes_written != sizeof(measure_packet)) {
//         std::cerr << "Error: Send failed (" << bytes_written << "/" << sizeof(measure_packet) << " bytes)" << std::endl;
//         return false;
//     }
//     return true;
// }

// // 发送停止报文 0X58 (大写X)
// bool sendStopContinuousPacket(int fd) {
//     unsigned char stop_packet[] = {0X58};

//     std::cout << "\n[Sending Stop Continuous Packet] (" << sizeof(stop_packet) << " bytes): ";
//     for (int i = 0; i < sizeof(stop_packet); i++) {
//         std::cout << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << (int)stop_packet[i] << " ";
//     }
//     std::cout << std::dec << std::endl;

//     int bytes_written = write(fd, stop_packet, sizeof(stop_packet));
//     if (bytes_written != sizeof(stop_packet)) {
//         std::cerr << "Error: Send stop failed (" << bytes_written << "/" << sizeof(stop_packet) << " bytes)" << std::endl;
//         return false;
//     }
//     return true;
// }

// // 发送单次测量指令（非连续模式）
// bool sendSingleMeasurePacket(int fd) {
//     //  (单次触发测量)
//     unsigned char single_packet[9] = {0xAA, 0x00, 0x00, 0x20, 0x00, 0x01, 0x00, 0x02, 0x23};
//     single_packet[8] = calculateChecksum(single_packet, sizeof(single_packet));

//     std::cout << "\n[Sending Single Measure Packet] (" << sizeof(single_packet) << " bytes): ";
//     for (int i = 0; i < sizeof(single_packet); i++) {
//         std::cout << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << (int)single_packet[i] << " ";
//     }
//     std::cout << std::dec << std::endl;

//     int bytes_written = write(fd, single_packet, sizeof(single_packet));
//     if (bytes_written != sizeof(single_packet)) {
//         std::cerr << "Error: Send single measure failed" << endl;
//         return false;
//     }
//     return true;
// }

// // 发送 开启激光 指令（对应文档 0xZZ=0x01）
// bool sendLaserOnPacket(int fd) {
//     // 按文档格式构造：Head(0xAA) RW/Addr(0x00) Register(0x01BE) PayloadCount(0x0001) Payload(0x00, 0x01)
//     unsigned char laser_on_packet[9] = {0xAA, 0x00, 0x01, 0xBE, 0x00, 0x01, 0x00, 0x01, 0x00};
//     // 计算并填充校验和
//     laser_on_packet[8] = calculateChecksum(laser_on_packet, sizeof(laser_on_packet));

//     std::cout << "\n[Sending Laser On Packet] (" << sizeof(laser_on_packet) << " bytes): ";
//     for (int i = 0; i < sizeof(laser_on_packet); i++) {
//         std::cout << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << (int)laser_on_packet[i] << " ";
//     }
//     std::cout << std::dec << std::endl;

//     int bytes_written = write(fd, laser_on_packet, sizeof(laser_on_packet));
//     if (bytes_written != sizeof(laser_on_packet)) {
//         std::cerr << "Error: Send laser on failed (" << bytes_written << "/" << sizeof(laser_on_packet) << " bytes)" << std::endl;
//         return false;
//     }
//     return true;
// }

// // 发送 关闭激光 指令（对应文档 0xZZ=0x00）
// bool sendLaserOffPacket(int fd) {
//     // 按文档格式构造：Head(0xAA) RW/Addr(0x00) Register(0x01BE) PayloadCount(0x0001) Payload(0x00, 0x00)
//     unsigned char laser_off_packet[9] = {0xAA, 0x00, 0x01, 0xBE, 0x00, 0x01, 0x00, 0x00, 0x00};
//     // 计算并填充校验和
//     laser_off_packet[8] = calculateChecksum(laser_off_packet, sizeof(laser_off_packet));

//     std::cout << "\n[Sending Laser Off Packet] (" << sizeof(laser_off_packet) << " bytes): ";
//     for (int i = 0; i < sizeof(laser_off_packet); i++) {
//         std::cout << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << (int)laser_off_packet[i] << " ";
//     }
//     std::cout << std::dec << std::endl;

//     int bytes_written = write(fd, laser_off_packet, sizeof(laser_off_packet));
//     if (bytes_written != sizeof(laser_off_packet)) {
//         std::cerr << "Error: Send laser off failed (" << bytes_written << "/" << sizeof(laser_off_packet) << " bytes)" << std::endl;
//         return false;
//     }
//     return true;
// }

// void handleSignal(int sig) {
//     cout << "\n>>> Ctrl+C Pressed <<<" << endl;
//     cout << "Waiting for parsing thread to finish all new data..." << endl;

//     // 停止测量
//     g_is_running = false;
//     sendStopContinuousPacket(g_serial_fd);
//     this_thread::sleep_for(chrono::milliseconds(200));

//     // 通知解析线程退出
//     g_parse_exit_flag = true;

//     // 等待解析完成
//     while (!g_parse_completed) {
//         this_thread::sleep_for(chrono::milliseconds(50));
//     }

//     // 关闭资源
//     if (g_outfile.is_open()) g_outfile.close();
//     if (g_serial_fd != -1) close(g_serial_fd);

//     cout << "All resources closed. Program exit safely." << endl;
//     exit(0);
// }

// // ###########################################################################
// // 循环单次测量线程（严格固定周期版）
// // 周期时间 直接在这里修改！单位：毫秒
// // 例如：3000 = 3秒一次  ｜ 1000=1秒 ｜ 500=0.5秒
// #define FIXED_LOOP_INTERVAL 1000
// // ###########################################################################

// // 单次模式读取有效帧并写入日志（带毫秒级时间戳+帧序号）
// void loopSingleMeasure(int fd, std::ofstream& outfile) {
//     unsigned char buffer[BUFFER_SIZE];
//     int buffer_pos = 0;
//     int local_frame_count = 0;

//     auto next_run_time = std::chrono::steady_clock::now();

//     while (g_is_running) {
//         sendSingleMeasurePacket(fd);

//         auto timeout_end = std::chrono::steady_clock::now() + std::chrono::milliseconds(FIXED_LOOP_INTERVAL);
//         bool frame_received = false;

//         while (std::chrono::steady_clock::now() < timeout_end && g_is_running) {
//             int bytes_read = read(fd, buffer + buffer_pos, BUFFER_SIZE - buffer_pos);
//             if (bytes_read > 0) {
//                 buffer_pos += bytes_read;

//                 while (buffer_pos >= 13 && g_is_running && !frame_received) {
//                     if (buffer[0] == 0xAA && buffer[3] == 0x22) {
//                         local_frame_count++;

//                         auto now = std::chrono::system_clock::now();
//                         std::time_t now_t = std::chrono::system_clock::to_time_t(now);
//                         auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;

//                         char time_buf[30];
//                         strftime(time_buf, sizeof(time_buf), "%Y-%m-%d %H:%M:%S", localtime(&now_t));
//                         std::stringstream ss;
//                         ss << time_buf << "." << std::setw(3) << std::setfill('0') << ms.count();
//                         std::string full_time = ss.str();

//                         outfile << full_time
//                                 << " INFO [Frame " << local_frame_count << "] : ";
//                         for (int i = 0; i < 13; i++) {
//                             outfile << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << (int)buffer[i] << " ";
//                         }
//                         outfile << std::dec << endl;
//                         outfile.flush();

//                         cout << "[" << full_time << "] Single Frame " << local_frame_count << " -> saved" << endl;

//                         memmove(buffer, buffer + 13, buffer_pos - 13);
//                         buffer_pos -= 13;
//                         frame_received = true;
//                     } else {
//                         memmove(buffer, buffer + 1, buffer_pos - 1);
//                         buffer_pos -= 1;
//                     }
//                 }
//             } else {
//                 usleep(200);
//             }
//         }
//     }

//     cout << "loopSingleMeasure thread exit" << endl;
// }

// // 连续模式读取有效帧并写入日志（带毫秒级时间戳+帧序号）
// void readAndWriteContinuous(int fd, std::ofstream& outfile)
// {
//     unsigned char buffer[BUFFER_SIZE];
//     int buffer_pos = 0;
//     auto start_time = std::chrono::steady_clock::now();

//     while (g_is_running)
//     {
//         auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
//             std::chrono::steady_clock::now() - start_time).count();

//         if (elapsed > READ_TIMEOUT_MS)
//         {
//             std::cerr << "Warning: No valid data received for " << READ_TIMEOUT_MS << "ms" << std::endl;
//             start_time = std::chrono::steady_clock::now();
//         }

//         int bytes_read = read(fd, buffer + buffer_pos, BUFFER_SIZE - buffer_pos);
//         if (bytes_read > 0)
//         {
//             buffer_pos += bytes_read;
//             start_time = std::chrono::steady_clock::now();

//             // 循环解析完整13字节帧
//             while (buffer_pos >= 13 && g_is_running)
//             {
//                 // 正确帧：帧头AA + 功能码22
//                 if (buffer[0] == 0xAA && buffer[3] == 0x22)
//                 {
//                     g_frame_count++;

//                     // ===================== 毫秒级时间戳 =====================
//                     auto now = std::chrono::system_clock::now();
//                     std::time_t now_t = std::chrono::system_clock::to_time_t(now);
//                     auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;

//                     char time_buf[30];
//                     strftime(time_buf, sizeof(time_buf), "%Y-%m-%d %H:%M:%S", localtime(&now_t));

//                     // 拼接成：2025-05-29 17:30:45.123
//                     std::stringstream ss;
//                     ss << time_buf << "." << std::setw(3) << std::setfill('0') << milliseconds.count();
//                     std::string full_time = ss.str();

//                     // ===================== 写入文件 =====================
//                     outfile << full_time 
//                             << " INFO [Frame " << g_frame_count << "] : ";
                    
//                     for (int i = 0; i < 13; i++)
//                     {
//                         outfile << std::hex << std::uppercase 
//                                 << std::setw(2) << std::setfill('0')
//                                 << (int)buffer[i] << " ";
//                     }
//                     outfile << std::dec << std::endl;
//                     outfile.flush();

//                     // ===================== 终端打印 =====================
//                     std::cout << "[" << full_time << "] "
//                               << "Valid Frame " << g_frame_count << " -> saved to log" << std::endl;

//                     // 移除已处理的正确帧
//                     memmove(buffer, buffer + 13, buffer_pos - 13);
//                     buffer_pos -= 13;
//                 }
//                 else
//                 {
//                     memmove(buffer, buffer + 1, buffer_pos - 1);
//                     buffer_pos -= 1;
//                 }
//             }
//         }
//         else
//         {
//             std::this_thread::sleep_for(std::chrono::microseconds(200));
//         }
//     }
// }


// // Keyboard input thread: Press 1/2/3/4 + Enter to execute
// void inputThread() {
//     char cmd;
//     while (true) {
//         std::cout << "\nEnter command (1=Start Measure, 2=Stop Measure, 3=Laser ON, 4=Laser OFF, Ctrl+C=Exit): ";
//         std::cin >> cmd;

//         if (cmd == '1') {
//             if (g_is_running) {
//                 std::cout << "Measurement is already running, no need to start again." << std::endl;
//                 continue;
//             }

//             std::cout << "\n========================================" << std::endl;
//             std::cout << "Pressed 1 + Enter -> Start continuous measurement" << std::endl;
//             std::cout << "========================================" << std::endl;

//             g_outfile.open("load.txt", std::ios::out | std::ios::app);
//             if (!g_outfile.is_open()) {
//                 std::cerr << "Error: Failed to open load.txt" << std::endl;
//                 continue;
//             }

//             sendContinuousMeasurePacket(g_serial_fd);
//             g_is_running = true;
//             g_frame_count = 0;

//             std::thread(readAndWriteContinuous, g_serial_fd, std::ref(g_outfile)).detach();
//         }
//         else if (cmd == '2') {
//             if (!g_is_running) {
//                 std::cout << "Measurement is not running, no need to stop." << std::endl;
//                 continue;
//             }

//             std::cout << "\n========================================" << std::endl;
//             std::cout << "Pressed 2 + Enter -> Stop continuous measurement" << std::endl;
//             std::cout << "========================================" << std::endl;

//             g_is_running = false;
//             sendStopContinuousPacket(g_serial_fd);

//             if (g_outfile.is_open())
//                 g_outfile.close();

//             std::cout << "Measurement stopped. You can press 1 to start again." << std::endl;
//         }
//         else if (cmd == '3') {
//             std::cout << "\n========================================" << std::endl;
//             std::cout << "Pressed 3 + Enter -> Turn Laser ON" << std::endl;
//             std::cout << "========================================" << std::endl;
//             sendLaserOnPacket(g_serial_fd);
//             std::cout << "Laser ON command sent successfully!" << std::endl;
//         }
//         else if (cmd == '4') {
//             std::cout << "\n========================================" << std::endl;
//             std::cout << "Pressed 4 + Enter -> Turn Laser OFF" << std::endl;
//             std::cout << "========================================" << std::endl;
//             sendLaserOffPacket(g_serial_fd);
//             std::cout << "Laser OFF command sent successfully!" << std::endl;
//         }
//         else if (cmd == '5') {
//             if (g_is_running) {
//                 cout << "Already running, stop first (press 2)" << endl;
//                 continue;
//             }

//             cout << "\n========================================" << endl;
//             cout << "Pressed 5 + Enter -> Loop Single Measure" << endl;
//             cout << "========================================" << endl;

//             g_outfile.open("load.txt", ios::out | ios::app);
//             if (!g_outfile.is_open()) {
//                 cerr << "Error: open load.txt failed" << endl;
//                 continue;
//             }

//             g_is_running = true;

//             std::thread(loopSingleMeasure, g_serial_fd, std::ref(g_outfile)).detach();
//         }
//         else {
//             std::cout << "Invalid command! Please enter 1 / 2 / 3 / 4" << std::endl;
//         }
//         std::this_thread::sleep_for(std::chrono::milliseconds(200));
//     }
// }

// // 后台解析线程（兼容毫秒级时间戳）
// void parseLogThread() {
//     ifstream log_file("load.txt");
//     ofstream result_file("result.txt", ios::app);

//     if (!log_file) {
//         cerr << "parseLogThread: Error -> cannot open load.txt" << endl;
//         return;
//     }

//     log_file.seekg(0, ios::end);
//     cout << "parseLogThread: Started -> Only parse NEW data" << endl;

//     string line;
//     while (true) {
//         bool has_new_data = false;
//         log_file.clear();

//         while (getline(log_file, line)) {
//             has_new_data = true;

//             if (line.find("INFO [Frame ") != string::npos) 
//             {
//                 istringstream iss(line);
//                 string date, time_with_ms, info, frame_part, frame_num, colon;
                
//                 // 直接读取：日期 + 带毫秒的时间
//                 iss >> date >> time_with_ms >> info >> frame_part >> frame_num >> colon;
//                 string full_frame = frame_part + " " + frame_num;

//                 unsigned char buf[13] = {0};
//                 int idx = 0;
//                 string hex;

//                 while (iss >> hex && idx < 13) {
//                     try {
//                         buf[idx++] = stoul(hex, nullptr, 16);
//                     } catch (...) {
//                         continue;
//                     }
//                 }

//                 if (idx == 13 && buf[0] == 0xAA && buf[3] == 0x22) {
//                     int dist_mm = (buf[6] << 24) | (buf[7] << 16) | (buf[8] << 8) | buf[9];
//                     double dist_m = dist_mm / 1000.0;

//                     // 输出带毫秒的结果
//                     result_file << date << " " << time_with_ms << " " << info << " " << full_frame
//                                 << " Distance: " << dist_mm << " mm (" 
//                                 << fixed << setprecision(3) << dist_m << " m)" << endl;
//                     result_file.flush();

//                     cout << date << " " << time_with_ms << " " << full_frame
//                          << " Parsed OK: " << dist_mm << " mm → " 
//                          << fixed << setprecision(3) << dist_m << " m" << endl;
//                 }
//             }
//         }

//         if (g_parse_exit_flag && !has_new_data) {
//             g_parse_completed = true;
//             break;
//         }

//         this_thread::sleep_for(chrono::milliseconds(80));
//     }

//     result_file.close();
//     log_file.close();
//     cout << "parseLogThread: All data parsed -> Exit" << endl;
// }

// int main() {
//     // Register Ctrl+C signal handler
//     signal(SIGINT, handleSignal);

//     // 启动后台解析线程
//     thread parse_thread(parseLogThread);
//     parse_thread.detach();

//     // Grant permission and initialize serial port
//     if (!grantSerialPortPermission()) return 1;
//     g_serial_fd = initSerialPort();
//     if (g_serial_fd == -1) return 1;

//     // Power-on delay
//     std::cout << "\n=== Step 1: Sensor power-up delay (" << POWER_ON_DELAY_MS << "ms) ===" << std::endl;
//     std::this_thread::sleep_for(std::chrono::milliseconds(POWER_ON_DELAY_MS));

//     // Auto send 0x55 for baud rate matching
//     std::cout << "\n=== Step 2: Auto send 0x55 for baud rate matching ===" << std::endl;
//     unsigned char baud_packet[] = {0x55};
//     write(g_serial_fd, baud_packet, sizeof(baud_packet));
//     std::cout << "0x55 baud rate match command sent successfully" << std::endl;
//     std::this_thread::sleep_for(std::chrono::milliseconds(500));

//     // System ready menu
//     std::cout << "\n========================================" << std::endl;
//     std::cout << "System initialization completed!" << std::endl;
//     std::cout << "Press 1 + Enter -> Start continuous measurement" << std::endl;
//     std::cout << "Press 2 + Enter -> Stop continuous measurement" << std::endl;
//     std::cout << "Press 3 + Enter -> Laser ON" << std::endl;
//     std::cout << "Press 4 + Enter -> Laser OFF" << std::endl;
//     std::cout << "========================================" << std::endl;

//     // Start input command loop
//     inputThread();

//     // Cleanup resources
//     if (g_outfile.is_open()) g_outfile.close();
//     close(g_serial_fd);
//     return 0;
// }

// #include <iostream>           //单个测距仪 测试过，可以正常运行,只显示到秒   g++ laser.cpp -o laser -std=c++11 -pthread
// #include <fcntl.h>
// #include <termios.h>
// #include <unistd.h>
// #include <cstring>
// #include <iomanip>
// #include <chrono>
// #include <thread>
// #include <cstdlib>
// #include <errno.h>
// #include <fstream>
// #include <sstream>
// #include <string>
// #include <ctime>
// #include <signal.h>
// #include <atomic> 
// #include <iomanip> 

// using namespace std; 

// // 核心参数
// const char* SERIAL_PORT = "/dev/ttyS1";
// const int BAUDRATE = B115200;
// const int BUFFER_SIZE = 1024;
// const int POWER_ON_DELAY_MS = 150;
// const int READ_TIMEOUT_MS = 4000;

// atomic<bool> g_parse_exit_flag{false};
// atomic<bool> g_parse_completed{false};

// // 全局句柄 & 状态
// static int g_serial_fd = -1;
// static std::ofstream g_outfile;
// static bool g_is_running = false;
// static int g_frame_count = 0;

// // 信号处理：Ctrl+C 优雅退出
// void handleSignal(int sig);

// // 串口赋权
// bool grantSerialPortPermission() {
//     std::cout << "=== Step 0: Grant serial port permission ===" << std::endl;
//     std::string chmod_cmd = "chmod 666 " + std::string(SERIAL_PORT);
//     int ret = system(chmod_cmd.c_str());

//     if (ret == -1) {
//         std::cerr << "Error: Failed to execute chmod command" << std::endl;
//         return false;
//     } else if (WEXITSTATUS(ret) != 0) {
//         std::cerr << "Warning: chmod failed (run program with sudo)" << std::endl;
//         return false;
//     }

//     std::cout << "Success: Permission granted to " << SERIAL_PORT << std::endl;
//     return true;
// }

// // 初始化串口
// int initSerialPort() {
//     int fd = open(SERIAL_PORT, O_RDWR | O_NOCTTY);
//     if (fd == -1) {
//         std::cerr << "Error: Failed to open " << SERIAL_PORT << std::endl;
//         return -1;
//     }

//     struct termios tty;
//     memset(&tty, 0, sizeof(tty));
//     if (tcgetattr(fd, &tty) != 0) {
//         std::cerr << "Error: Get serial attr failed" << std::endl;
//         close(fd);
//         return -1;
//     }

//     cfsetospeed(&tty, BAUDRATE);
//     cfsetispeed(&tty, BAUDRATE);
//     tty.c_cflag &= ~PARENB;
//     tty.c_cflag &= ~CSTOPB;
//     tty.c_cflag &= ~CSIZE;
//     tty.c_cflag |= CS8;
//     tty.c_cflag &= ~CRTSCTS;

//     tty.c_cflag |= CREAD | CLOCAL;

//     tty.c_lflag = 0;
//     tty.c_oflag = 0;
//     tty.c_iflag = 0;

//     tty.c_cc[VTIME] = 0;
//     tty.c_cc[VMIN] = 0;

//     if (tcsetattr(fd, TCSANOW, &tty) != 0) {
//         std::cerr << "Error: Set serial attr failed" << std::endl;
//         close(fd);
//         return -1;
//     }
//     tcflush(fd, TCIOFLUSH);

//     std::cout << "Success: Serial port initialized (115200 8N1)" << std::endl;
//     return fd;
// }

// // 发送连续测量报文
// bool sendContinuousMeasurePacket(int fd) {
//     unsigned char measure_packet[] = {0xAA, 0x00, 0x00, 0x20, 0x00, 0x01, 0x00, 0x04, 0x25};

//     std::cout << "\n[Sending Continuous Measure Packet] (" << sizeof(measure_packet) << " bytes): ";
//     for (int i = 0; i < sizeof(measure_packet); i++) {
//         std::cout << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << (int)measure_packet[i] << " ";
//     }
//     std::cout << std::dec << std::endl;

//     int bytes_written = write(fd, measure_packet, sizeof(measure_packet));
//     if (bytes_written != sizeof(measure_packet)) {
//         std::cerr << "Error: Send failed (" << bytes_written << "/" << sizeof(measure_packet) << " bytes)" << std::endl;
//         return false;
//     }
//     return true;
// }

// // 发送停止报文 0X58 (大写X)
// bool sendStopContinuousPacket(int fd) {
//     unsigned char stop_packet[] = {0X58};

//     std::cout << "\n[Sending Stop Continuous Packet] (" << sizeof(stop_packet) << " bytes): ";
//     for (int i = 0; i < sizeof(stop_packet); i++) {
//         std::cout << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << (int)stop_packet[i] << " ";
//     }
//     std::cout << std::dec << std::endl;

//     int bytes_written = write(fd, stop_packet, sizeof(stop_packet));
//     if (bytes_written != sizeof(stop_packet)) {
//         std::cerr << "Error: Send stop failed (" << bytes_written << "/" << sizeof(stop_packet) << " bytes)" << std::endl;
//         return false;
//     }
//     return true;
// }


// // 计算校验和（按你模组协议，不包含帧头 0xAA）
// static unsigned char calculateChecksum(const unsigned char* packet, int length) {
//     unsigned char sum = 0;
//     // 校验和计算：从第1字节开始到倒数第2字节结束
//     for (int i = 1; i < length - 1; ++i) {
//         sum += packet[i];
//     }
//     return sum;
// }

// // 发送 开启激光 指令（对应文档 0xZZ=0x01）
// bool sendLaserOnPacket(int fd) {
//     // 按文档格式构造：Head(0xAA) RW/Addr(0x00) Register(0x01BE) PayloadCount(0x0001) Payload(0x00, 0x01)
//     unsigned char laser_on_packet[9] = {0xAA, 0x00, 0x01, 0xBE, 0x00, 0x01, 0x00, 0x01, 0x00};
//     // 计算并填充校验和
//     laser_on_packet[8] = calculateChecksum(laser_on_packet, sizeof(laser_on_packet));

//     std::cout << "\n[Sending Laser On Packet] (" << sizeof(laser_on_packet) << " bytes): ";
//     for (int i = 0; i < sizeof(laser_on_packet); i++) {
//         std::cout << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << (int)laser_on_packet[i] << " ";
//     }
//     std::cout << std::dec << std::endl;

//     int bytes_written = write(fd, laser_on_packet, sizeof(laser_on_packet));
//     if (bytes_written != sizeof(laser_on_packet)) {
//         std::cerr << "Error: Send laser on failed (" << bytes_written << "/" << sizeof(laser_on_packet) << " bytes)" << std::endl;
//         return false;
//     }
//     return true;
// }

// // 发送 关闭激光 指令（对应文档 0xZZ=0x00）
// bool sendLaserOffPacket(int fd) {
//     // 按文档格式构造：Head(0xAA) RW/Addr(0x00) Register(0x01BE) PayloadCount(0x0001) Payload(0x00, 0x00)
//     unsigned char laser_off_packet[9] = {0xAA, 0x00, 0x01, 0xBE, 0x00, 0x01, 0x00, 0x00, 0x00};
//     // 计算并填充校验和
//     laser_off_packet[8] = calculateChecksum(laser_off_packet, sizeof(laser_off_packet));

//     std::cout << "\n[Sending Laser Off Packet] (" << sizeof(laser_off_packet) << " bytes): ";
//     for (int i = 0; i < sizeof(laser_off_packet); i++) {
//         std::cout << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << (int)laser_off_packet[i] << " ";
//     }
//     std::cout << std::dec << std::endl;

//     int bytes_written = write(fd, laser_off_packet, sizeof(laser_off_packet));
//     if (bytes_written != sizeof(laser_off_packet)) {
//         std::cerr << "Error: Send laser off failed (" << bytes_written << "/" << sizeof(laser_off_packet) << " bytes)" << std::endl;
//         return false;
//     }
//     return true;
// }

// void handleSignal(int sig) {
//     cout << "\n>>> Ctrl+C Pressed <<<" << endl;
//     cout << "Waiting for parsing thread to finish all new data..." << endl;

//     // 停止测量
//     g_is_running = false;
//     sendStopContinuousPacket(g_serial_fd);
//     this_thread::sleep_for(chrono::milliseconds(200));

//     // 通知解析线程退出
//     g_parse_exit_flag = true;

//     // 等待解析完成
//     while (!g_parse_completed) {
//         this_thread::sleep_for(chrono::milliseconds(50));
//     }

//     // 关闭资源
//     if (g_outfile.is_open()) g_outfile.close();
//     if (g_serial_fd != -1) close(g_serial_fd);

//     cout << "All resources closed. Program exit safely." << endl;
//     exit(0);
// }

// // 读取有效帧并写入日志（带时间戳+帧序号，全英文）
// void readAndWriteContinuous(int fd, std::ofstream& outfile)
// {
//     unsigned char buffer[BUFFER_SIZE];
//     int buffer_pos = 0;
//     auto start_time = std::chrono::steady_clock::now();

//     while (g_is_running)
//     {
//         auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
//             std::chrono::steady_clock::now() - start_time).count();

//         if (elapsed > READ_TIMEOUT_MS)
//         {
//             std::cerr << "Warning: No valid data received for " << READ_TIMEOUT_MS << "ms" << std::endl;
//             start_time = std::chrono::steady_clock::now();
//         }

//         int bytes_read = read(fd, buffer + buffer_pos, BUFFER_SIZE - buffer_pos);
//         if (bytes_read > 0)
//         {
//             buffer_pos += bytes_read;
//             start_time = std::chrono::steady_clock::now();

//             // 循环解析完整13字节帧
//             while (buffer_pos >= 13 && g_is_running)
//             {
//                 // 正确帧：帧头AA + 功能码22
//                 if (buffer[0] == 0xAA && buffer[3] == 0x22)
//                 {
//                     // 自增有效帧编号
//                     g_frame_count++;

//                     // ===================== 时间戳 =====================
//                     auto now = std::chrono::system_clock::now();
//                     std::time_t now_t = std::chrono::system_clock::to_time_t(now);
//                     char time_buf[30];
//                     strftime(time_buf, sizeof(time_buf), "%Y-%m-%d %H:%M:%S", localtime(&now_t));

//                     // ===================== 写入文件 =====================
//                     outfile << time_buf 
//                             << " INFO [Frame " << g_frame_count << "] : ";
                    
//                     for (int i = 0; i < 13; i++)
//                     {
//                         outfile << std::hex << std::uppercase 
//                                 << std::setw(2) << std::setfill('0')
//                                 << (int)buffer[i] << " ";
//                     }
//                     outfile << std::dec << std::endl;
//                     outfile.flush();

//                     // ===================== 终端打印 =====================
//                     std::cout << "[" << time_buf << "] "
//                               << "Valid Frame " << g_frame_count << " -> saved to log" << std::endl;

//                     // 移除已处理的正确帧
//                     memmove(buffer, buffer + 13, buffer_pos - 13);
//                     buffer_pos -= 13;
//                 }
//                 else
//                 {
//                     // 无效字节：干扰数据，直接丢弃
//                     memmove(buffer, buffer + 1, buffer_pos - 1);
//                     buffer_pos -= 1;
//                 }
//             }
//         }
//         else
//         {
//             std::this_thread::sleep_for(std::chrono::microseconds(200));
//         }
//     }
// }

// // Keyboard input thread: Press 1/2/3/4 + Enter to execute
// void inputThread() {
//     char cmd;
//     while (true) {
//         std::cout << "\nEnter command (1=Start Measure, 2=Stop Measure, 3=Laser ON, 4=Laser OFF, Ctrl+C=Exit): ";
//         std::cin >> cmd;

//         if (cmd == '1') {
//             if (g_is_running) {
//                 std::cout << "Measurement is already running, no need to start again." << std::endl;
//                 continue;
//             }

//             std::cout << "\n========================================" << std::endl;
//             std::cout << "Pressed 1 + Enter -> Start continuous measurement" << std::endl;
//             std::cout << "========================================" << std::endl;

//             g_outfile.open("load.txt", std::ios::out | std::ios::app);
//             if (!g_outfile.is_open()) {
//                 std::cerr << "Error: Failed to open load.txt" << std::endl;
//                 continue;
//             }

//             sendContinuousMeasurePacket(g_serial_fd);
//             g_is_running = true;
//             g_frame_count = 0;

//             std::thread(readAndWriteContinuous, g_serial_fd, std::ref(g_outfile)).detach();
//         }
//         else if (cmd == '2') {
//             if (!g_is_running) {
//                 std::cout << "Measurement is not running, no need to stop." << std::endl;
//                 continue;
//             }

//             std::cout << "\n========================================" << std::endl;
//             std::cout << "Pressed 2 + Enter -> Stop continuous measurement" << std::endl;
//             std::cout << "========================================" << std::endl;

//             g_is_running = false;
//             sendStopContinuousPacket(g_serial_fd);

//             if (g_outfile.is_open())
//                 g_outfile.close();

//             std::cout << "Measurement stopped. You can press 1 to start again." << std::endl;
//         }
//         else if (cmd == '3') {
//             std::cout << "\n========================================" << std::endl;
//             std::cout << "Pressed 3 + Enter -> Turn Laser ON" << std::endl;
//             std::cout << "========================================" << std::endl;
//             sendLaserOnPacket(g_serial_fd);
//             std::cout << "Laser ON command sent successfully!" << std::endl;
//         }
//         else if (cmd == '4') {
//             std::cout << "\n========================================" << std::endl;
//             std::cout << "Pressed 4 + Enter -> Turn Laser OFF" << std::endl;
//             std::cout << "========================================" << std::endl;
//             sendLaserOffPacket(g_serial_fd);
//             std::cout << "Laser OFF command sent successfully!" << std::endl;
//         }
//         else {
//             std::cout << "Invalid command! Please enter 1 / 2 / 3 / 4" << std::endl;
//         }
//         std::this_thread::sleep_for(std::chrono::milliseconds(200));
//     }
// }

// // 新增：后台解析线程（只解析新数据，退出前读完）
// // ==============================================
// void parseLogThread() {
//     ifstream log_file("load.txt");
//     ofstream result_file("result.txt", ios::app);

//     if (!log_file) {
//         cerr << "parseLogThread: Error -> cannot open load.txt" << endl;
//         return;
//     }

//     // 跳到末尾，只解析新数据
//     log_file.seekg(0, ios::end);
//     cout << "parseLogThread: Started -> Only parse NEW data" << endl;

//     string line;
//     while (true) {
//         bool has_new_data = false;
//         log_file.clear();

//         while (getline(log_file, line)) {
//             has_new_data = true;

//             // 匹配有效帧行
//             if (line.find("INFO [Frame ") != string::npos) 
//             {
//                 istringstream iss(line);
//                 string date, time_, info, frame_part, frame_num, colon;
                
//                 // 按你成功测试的格式读取
//                 iss >> date >> time_ >> info >> frame_part >> frame_num >> colon;
//                 string full_frame = frame_part + " " + frame_num;

//                 unsigned char buf[13] = {0};
//                 int idx = 0;
//                 string hex;

//                 // 读取13字节原始报文
//                 while (iss >> hex && idx < 13) {
//                     try {
//                         buf[idx++] = stoul(hex, nullptr, 16);
//                     } catch (...) {
//                         continue;
//                     }
//                 }

//                 // 校验帧头 + 功能码，解析距离
//                 if (idx == 13 && buf[0] == 0xAA && buf[3] == 0x22) {
//                     int dist_mm = (buf[6] << 24) | (buf[7] << 16) | (buf[8] << 8) | buf[9];
//                     double dist_m = dist_mm / 1000.0;

//                     // 写入结果文件
//                     result_file << date << " " << time_ << " " << info << " " << full_frame
//                                 << " Distance: " << dist_mm << " mm (" 
//                                 << fixed << setprecision(3) << dist_m << " m)" << endl;
//                     result_file.flush();

//                     // 终端打印解析结果
//                     cout << date << " " << time_ << " " << full_frame
//                          << " Parsed OK: " << dist_mm << " mm → " 
//                          << fixed << setprecision(3) << dist_m << " m" << endl;
//                 }
//             }
//         }

//         // 退出信号处理
//         if (g_parse_exit_flag && !has_new_data) {
//             g_parse_completed = true;
//             break;
//         }

//         this_thread::sleep_for(chrono::milliseconds(80));
//     }

//     result_file.close();
//     log_file.close();
//     cout << "parseLogThread: All data parsed -> Exit" << endl;
// }

// int main() {
//     // Register Ctrl+C signal handler
//     signal(SIGINT, handleSignal);

//     // 启动后台解析线程
//     thread parse_thread(parseLogThread);
//     parse_thread.detach();

//     // Grant permission and initialize serial port
//     if (!grantSerialPortPermission()) return 1;
//     g_serial_fd = initSerialPort();
//     if (g_serial_fd == -1) return 1;

//     // Power-on delay
//     std::cout << "\n=== Step 1: Sensor power-up delay (" << POWER_ON_DELAY_MS << "ms) ===" << std::endl;
//     std::this_thread::sleep_for(std::chrono::milliseconds(POWER_ON_DELAY_MS));

//     // Auto send 0x55 for baud rate matching
//     std::cout << "\n=== Step 2: Auto send 0x55 for baud rate matching ===" << std::endl;
//     unsigned char baud_packet[] = {0x55};
//     write(g_serial_fd, baud_packet, sizeof(baud_packet));
//     std::cout << "0x55 baud rate match command sent successfully" << std::endl;
//     std::this_thread::sleep_for(std::chrono::milliseconds(500));

//     // System ready menu
//     std::cout << "\n========================================" << std::endl;
//     std::cout << "System initialization completed!" << std::endl;
//     std::cout << "Press 1 + Enter -> Start continuous measurement" << std::endl;
//     std::cout << "Press 2 + Enter -> Stop continuous measurement" << std::endl;
//     std::cout << "Press 3 + Enter -> Laser ON" << std::endl;
//     std::cout << "Press 4 + Enter -> Laser OFF" << std::endl;
//     std::cout << "========================================" << std::endl;

//     // Start input command loop
//     inputThread();

//     // Cleanup resources
//     if (g_outfile.is_open()) g_outfile.close();
//     close(g_serial_fd);
//     return 0;
// }



// #include <iostream>           //单个测距仪可以运行，已测试
// #include <fcntl.h>
// #include <termios.h>
// #include <unistd.h>
// #include <cstring>
// #include <iomanip>
// #include <chrono>
// #include <thread>
// #include <cstdlib>
// #include <errno.h>
// #include <fstream>
// #include <sstream>
// #include <string>
// #include <ctime>
// #include <signal.h>

// // 核心参数
// const char* SERIAL_PORT = "/dev/ttyS1";
// const int BAUDRATE = B115200;
// const int BUFFER_SIZE = 1024;
// const int POWER_ON_DELAY_MS = 150;
// const int READ_TIMEOUT_MS = 4000;

// // 全局句柄 & 状态
// static int g_serial_fd = -1;
// static std::ofstream g_outfile;
// static bool g_is_running = false;
// static int g_frame_count = 0;

// // 信号处理：Ctrl+C 优雅退出
// void handleSignal(int sig);

// // 串口赋权
// bool grantSerialPortPermission() {
//     std::cout << "=== Step 0: Grant serial port permission ===" << std::endl;
//     std::string chmod_cmd = "chmod 666 " + std::string(SERIAL_PORT);
//     int ret = system(chmod_cmd.c_str());

//     if (ret == -1) {
//         std::cerr << "Error: Failed to execute chmod command" << std::endl;
//         return false;
//     } else if (WEXITSTATUS(ret) != 0) {
//         std::cerr << "Warning: chmod failed (run program with sudo)" << std::endl;
//         return false;
//     }

//     std::cout << "Success: Permission granted to " << SERIAL_PORT << std::endl;
//     return true;
// }

// // 初始化串口
// int initSerialPort() {
//     int fd = open(SERIAL_PORT, O_RDWR | O_NOCTTY);
//     if (fd == -1) {
//         std::cerr << "Error: Failed to open " << SERIAL_PORT << std::endl;
//         return -1;
//     }

//     struct termios tty;
//     memset(&tty, 0, sizeof(tty));
//     if (tcgetattr(fd, &tty) != 0) {
//         std::cerr << "Error: Get serial attr failed" << std::endl;
//         close(fd);
//         return -1;
//     }

//     cfsetospeed(&tty, BAUDRATE);
//     cfsetispeed(&tty, BAUDRATE);
//     tty.c_cflag &= ~PARENB;
//     tty.c_cflag &= ~CSTOPB;
//     tty.c_cflag &= ~CSIZE;
//     tty.c_cflag |= CS8;
//     tty.c_cflag &= ~CRTSCTS;

//     tty.c_cflag |= CREAD | CLOCAL;

//     tty.c_lflag = 0;
//     tty.c_oflag = 0;
//     tty.c_iflag = 0;

//     tty.c_cc[VTIME] = 0;
//     tty.c_cc[VMIN] = 0;

//     if (tcsetattr(fd, TCSANOW, &tty) != 0) {
//         std::cerr << "Error: Set serial attr failed" << std::endl;
//         close(fd);
//         return -1;
//     }
//     tcflush(fd, TCIOFLUSH);

//     std::cout << "Success: Serial port initialized (115200 8N1)" << std::endl;
//     return fd;
// }

// // 发送连续测量报文
// bool sendContinuousMeasurePacket(int fd) {
//     unsigned char measure_packet[] = {0xAA, 0x00, 0x00, 0x20, 0x00, 0x01, 0x00, 0x04, 0x25};

//     std::cout << "\n[Sending Continuous Measure Packet] (" << sizeof(measure_packet) << " bytes): ";
//     for (int i = 0; i < sizeof(measure_packet); i++) {
//         std::cout << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << (int)measure_packet[i] << " ";
//     }
//     std::cout << std::dec << std::endl;

//     int bytes_written = write(fd, measure_packet, sizeof(measure_packet));
//     if (bytes_written != sizeof(measure_packet)) {
//         std::cerr << "Error: Send failed (" << bytes_written << "/" << sizeof(measure_packet) << " bytes)" << std::endl;
//         return false;
//     }
//     return true;
// }

// // 发送停止报文 0X58 (大写X)
// bool sendStopContinuousPacket(int fd) {
//     unsigned char stop_packet[] = {0X58};

//     std::cout << "\n[Sending Stop Continuous Packet] (" << sizeof(stop_packet) << " bytes): ";
//     for (int i = 0; i < sizeof(stop_packet); i++) {
//         std::cout << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << (int)stop_packet[i] << " ";
//     }
//     std::cout << std::dec << std::endl;

//     int bytes_written = write(fd, stop_packet, sizeof(stop_packet));
//     if (bytes_written != sizeof(stop_packet)) {
//         std::cerr << "Error: Send stop failed (" << bytes_written << "/" << sizeof(stop_packet) << " bytes)" << std::endl;
//         return false;
//     }
//     return true;
// }


// // 计算校验和（按你模组协议，不包含帧头 0xAA）
// static unsigned char calculateChecksum(const unsigned char* packet, int length) {
//     unsigned char sum = 0;
//     // 校验和计算：从第1字节开始到倒数第2字节结束
//     for (int i = 1; i < length - 1; ++i) {
//         sum += packet[i];
//     }
//     return sum;
// }

// // 发送 开启激光 指令（对应文档 0xZZ=0x01）
// bool sendLaserOnPacket(int fd) {
//     // 按文档格式构造：Head(0xAA) RW/Addr(0x00) Register(0x01BE) PayloadCount(0x0001) Payload(0x00, 0x01)
//     unsigned char laser_on_packet[9] = {0xAA, 0x00, 0x01, 0xBE, 0x00, 0x01, 0x00, 0x01, 0x00};
//     // 计算并填充校验和
//     laser_on_packet[8] = calculateChecksum(laser_on_packet, sizeof(laser_on_packet));

//     std::cout << "\n[Sending Laser On Packet] (" << sizeof(laser_on_packet) << " bytes): ";
//     for (int i = 0; i < sizeof(laser_on_packet); i++) {
//         std::cout << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << (int)laser_on_packet[i] << " ";
//     }
//     std::cout << std::dec << std::endl;

//     int bytes_written = write(fd, laser_on_packet, sizeof(laser_on_packet));
//     if (bytes_written != sizeof(laser_on_packet)) {
//         std::cerr << "Error: Send laser on failed (" << bytes_written << "/" << sizeof(laser_on_packet) << " bytes)" << std::endl;
//         return false;
//     }
//     return true;
// }

// // 发送 关闭激光 指令（对应文档 0xZZ=0x00）
// bool sendLaserOffPacket(int fd) {
//     // 按文档格式构造：Head(0xAA) RW/Addr(0x00) Register(0x01BE) PayloadCount(0x0001) Payload(0x00, 0x00)
//     unsigned char laser_off_packet[9] = {0xAA, 0x00, 0x01, 0xBE, 0x00, 0x01, 0x00, 0x00, 0x00};
//     // 计算并填充校验和
//     laser_off_packet[8] = calculateChecksum(laser_off_packet, sizeof(laser_off_packet));

//     std::cout << "\n[Sending Laser Off Packet] (" << sizeof(laser_off_packet) << " bytes): ";
//     for (int i = 0; i < sizeof(laser_off_packet); i++) {
//         std::cout << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << (int)laser_off_packet[i] << " ";
//     }
//     std::cout << std::dec << std::endl;

//     int bytes_written = write(fd, laser_off_packet, sizeof(laser_off_packet));
//     if (bytes_written != sizeof(laser_off_packet)) {
//         std::cerr << "Error: Send laser off failed (" << bytes_written << "/" << sizeof(laser_off_packet) << " bytes)" << std::endl;
//         return false;
//     }
//     return true;
// }

// // 信号处理：Ctrl+C 优雅退出
// void handleSignal(int sig) {
//     std::cout << "\n\n[INFO] Received signal " << sig << ", stopping continuous measurement..." << std::endl;

//     g_is_running = false;
//     if (g_serial_fd != -1) {
//         sendStopContinuousPacket(g_serial_fd);
//         std::this_thread::sleep_for(std::chrono::milliseconds(200));
//         close(g_serial_fd);
//         g_serial_fd = -1;
//     }

//     if (g_outfile.is_open()) {
//         g_outfile.close();
//         std::cout << "[INFO] Output file closed." << std::endl;
//     }

//     std::cout << "[INFO] Program exited gracefully." << std::endl;
//     exit(EXIT_SUCCESS);
// }

// // 读取有效帧并写入日志（带时间戳+帧序号，全英文）
// void readAndWriteContinuous(int fd, std::ofstream& outfile)
// {
//     unsigned char buffer[BUFFER_SIZE];
//     int buffer_pos = 0;
//     auto start_time = std::chrono::steady_clock::now();

//     while (g_is_running)
//     {
//         auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
//             std::chrono::steady_clock::now() - start_time).count();

//         if (elapsed > READ_TIMEOUT_MS)
//         {
//             std::cerr << "Warning: No valid data received for " << READ_TIMEOUT_MS << "ms" << std::endl;
//             start_time = std::chrono::steady_clock::now();
//         }

//         int bytes_read = read(fd, buffer + buffer_pos, BUFFER_SIZE - buffer_pos);
//         if (bytes_read > 0)
//         {
//             buffer_pos += bytes_read;
//             start_time = std::chrono::steady_clock::now();

//             // 循环解析完整13字节帧
//             while (buffer_pos >= 13 && g_is_running)
//             {
//                 // 正确帧：帧头AA + 功能码22
//                 if (buffer[0] == 0xAA && buffer[3] == 0x22)
//                 {
//                     // 自增有效帧编号
//                     g_frame_count++;

//                     // ===================== 时间戳 =====================
//                     auto now = std::chrono::system_clock::now();
//                     std::time_t now_t = std::chrono::system_clock::to_time_t(now);
//                     char time_buf[30];
//                     strftime(time_buf, sizeof(time_buf), "%Y-%m-%d %H:%M:%S", localtime(&now_t));

//                     // ===================== 写入文件 =====================
//                     outfile << time_buf 
//                             << " INFO [Frame " << g_frame_count << "] : ";
                    
//                     for (int i = 0; i < 13; i++)
//                     {
//                         outfile << std::hex << std::uppercase 
//                                 << std::setw(2) << std::setfill('0')
//                                 << (int)buffer[i] << " ";
//                     }
//                     outfile << std::dec << std::endl;
//                     outfile.flush();

//                     // ===================== 终端打印 =====================
//                     std::cout << "[" << time_buf << "] "
//                               << "Valid Frame " << g_frame_count << " -> saved to log" << std::endl;

//                     // 移除已处理的正确帧
//                     memmove(buffer, buffer + 13, buffer_pos - 13);
//                     buffer_pos -= 13;
//                 }
//                 else
//                 {
//                     // 无效字节：干扰数据，直接丢弃
//                     memmove(buffer, buffer + 1, buffer_pos - 1);
//                     buffer_pos -= 1;
//                 }
//             }
//         }
//         else
//         {
//             std::this_thread::sleep_for(std::chrono::microseconds(200));
//         }
//     }
// }

// // Keyboard input thread: Press 1/2/3/4 + Enter to execute
// void inputThread() {
//     char cmd;
//     while (true) {
//         std::cout << "\nEnter command (1=Start Measure, 2=Stop Measure, 3=Laser ON, 4=Laser OFF, Ctrl+C=Exit): ";
//         std::cin >> cmd;

//         if (cmd == '1') {
//             if (g_is_running) {
//                 std::cout << "Measurement is already running, no need to start again." << std::endl;
//                 continue;
//             }

//             std::cout << "\n========================================" << std::endl;
//             std::cout << "Pressed 1 + Enter -> Start continuous measurement" << std::endl;
//             std::cout << "========================================" << std::endl;

//             g_outfile.open("load.txt", std::ios::out | std::ios::app);
//             if (!g_outfile.is_open()) {
//                 std::cerr << "Error: Failed to open load.txt" << std::endl;
//                 continue;
//             }

//             sendContinuousMeasurePacket(g_serial_fd);
//             g_is_running = true;
//             g_frame_count = 0;

//             std::thread(readAndWriteContinuous, g_serial_fd, std::ref(g_outfile)).detach();
//         }
//         else if (cmd == '2') {
//             if (!g_is_running) {
//                 std::cout << "Measurement is not running, no need to stop." << std::endl;
//                 continue;
//             }

//             std::cout << "\n========================================" << std::endl;
//             std::cout << "Pressed 2 + Enter -> Stop continuous measurement" << std::endl;
//             std::cout << "========================================" << std::endl;

//             g_is_running = false;
//             sendStopContinuousPacket(g_serial_fd);

//             if (g_outfile.is_open())
//                 g_outfile.close();

//             std::cout << "Measurement stopped. You can press 1 to start again." << std::endl;
//         }
//         else if (cmd == '3') {
//             std::cout << "\n========================================" << std::endl;
//             std::cout << "Pressed 3 + Enter -> Turn Laser ON" << std::endl;
//             std::cout << "========================================" << std::endl;
//             sendLaserOnPacket(g_serial_fd);
//             std::cout << "Laser ON command sent successfully!" << std::endl;
//         }
//         else if (cmd == '4') {
//             std::cout << "\n========================================" << std::endl;
//             std::cout << "Pressed 4 + Enter -> Turn Laser OFF" << std::endl;
//             std::cout << "========================================" << std::endl;
//             sendLaserOffPacket(g_serial_fd);
//             std::cout << "Laser OFF command sent successfully!" << std::endl;
//         }
//         else {
//             std::cout << "Invalid command! Please enter 1 / 2 / 3 / 4" << std::endl;
//         }
//         std::this_thread::sleep_for(std::chrono::milliseconds(200));
//     }
// }

// int main() {
//     // Register Ctrl+C signal handler
//     signal(SIGINT, handleSignal);

//     // Grant permission and initialize serial port
//     if (!grantSerialPortPermission()) return 1;
//     g_serial_fd = initSerialPort();
//     if (g_serial_fd == -1) return 1;

//     // Power-on delay
//     std::cout << "\n=== Step 1: Sensor power-up delay (" << POWER_ON_DELAY_MS << "ms) ===" << std::endl;
//     std::this_thread::sleep_for(std::chrono::milliseconds(POWER_ON_DELAY_MS));

//     // Auto send 0x55 for baud rate matching
//     std::cout << "\n=== Step 2: Auto send 0x55 for baud rate matching ===" << std::endl;
//     unsigned char baud_packet[] = {0x55};
//     write(g_serial_fd, baud_packet, sizeof(baud_packet));
//     std::cout << "0x55 baud rate match command sent successfully" << std::endl;
//     std::this_thread::sleep_for(std::chrono::milliseconds(500));

//     // System ready menu
//     std::cout << "\n========================================" << std::endl;
//     std::cout << "System initialization completed!" << std::endl;
//     std::cout << "Press 1 + Enter -> Start continuous measurement" << std::endl;
//     std::cout << "Press 2 + Enter -> Stop continuous measurement" << std::endl;
//     std::cout << "Press 3 + Enter -> Laser ON" << std::endl;
//     std::cout << "Press 4 + Enter -> Laser OFF" << std::endl;
//     std::cout << "========================================" << std::endl;

//     // Start input command loop
//     inputThread();

//     // Cleanup resources
//     if (g_outfile.is_open()) g_outfile.close();
//     close(g_serial_fd);
//     return 0;
// }