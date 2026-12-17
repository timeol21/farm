; ============================================================
; auto_send.ahk —— 定时向 ZCode 输入框发送"继续优化"消息
; 环境: Windows + AutoHotkey v2
; 安装 AutoHotkey(任选其一):
;   winget install -e AutoHotkey.AutoHotkey
;   或到 https://www.autohotkey.com/ 下载 v2 安装
; 用法:
;   1. 双击本文件运行(托盘出现绿色 H 图标)
;   2. 按 F9  启动/暂停 自动发送
;   3. 按 F10 退出脚本
; 注意:
;   - 脚本每次发送前会确认前台窗口标题含 "ZCode",
;     不匹配则跳过本次, 不会把文字敲进别的程序
;   - 会临时占用剪贴板(发送后自动恢复原内容)
; ============================================================
#Requires AutoHotkey v2.0
#SingleInstance Force

; ======================= 可配置区 ===========================
MSG_TEXT    := "继续自主迭代优化 E:\Desktop\QT\WorkpieceInspection 工程:界面细节/交互/性能/文档,直接改代码,不要问我确认。"
INTERVAL_MS := 90000          ; 发送间隔(毫秒), 建议 >= 60000
WIN_MATCH   := "ZCode"        ; ZCode 客户端窗口标题关键字
; ===========================================================

running := false

F9:: {                        ; F9: 启动 / 暂停
    global running, INTERVAL_MS
    running := !running
    if running {
        SetTimer(SendOnce, INTERVAL_MS)
        SendOnce()            ; 启动时立即发一条
    } else {
        SetTimer(SendOnce, 0)
    }
    TrayTip("自动发送", running ? "已启动: 每 " (INTERVAL_MS // 1000) " 秒一条" : "已暂停")
}

F10::ExitApp                  ; F10: 退出脚本

SendOnce() {
    global MSG_TEXT, WIN_MATCH
    if !WinExist(WIN_MATCH)
        return                ; 找不到 ZCode 窗口, 跳过本次
    if !WinActive(WIN_MATCH)
        WinActivate(WIN_MATCH)
    if !WinActive(WIN_MATCH)  ; 激活失败(可能被系统拦截), 跳过
        return
    savedClip := ClipboardAll()
    A_Clipboard := MSG_TEXT
    if !ClipWait(2) {         ; 剪贴板没就绪, 放弃本次
        A_Clipboard := savedClip
        return
    }
    Send "^v"                 ; 粘贴到输入框
    Sleep 300
    Send "{Enter}"            ; 发送
    Sleep 200
    A_Clipboard := savedClip  ; 恢复剪贴板
}
