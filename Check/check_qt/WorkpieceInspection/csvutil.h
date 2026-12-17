#ifndef CSVUTIL_H
#define CSVUTIL_H

#include <QStringList>
#include <QList>

class QWidget;
class QTableWidget;

// 把表格内容导出为 CSV(带 UTF-8 BOM, Excel 可直接打开中文), 成功返回 true。
// visibleOnly 为 true 时只导出当前未隐藏的行(配合报警页筛选)。
// summaryLines 非空时附在表格之后(每行一条, 调用方自行用逗号分列)。
// 纯 QtCore 实现, 无第三方依赖。
bool exportTableToCsv(QWidget *parent, QTableWidget *table,
                      const QString &defaultFileName, bool visibleOnly = false,
                      const QStringList &summaryLines = QStringList());

// —— 通用 CSV 写入(报表 / 日志复用) ——
// 直接写文件, 不弹对话框: 供导出接口被外部(脚本、MES、定时任务)程序化调用。
// header 为空则不写表头; rows 每行按列给出单元格文本(自动加引号转义);
// summaryLines 为已格式化的整行文本(不再拆分)。
// 成功返回 true; 失败时 err 带回原因。
bool writeCsvFile(const QString &path,
                  const QStringList &header,
                  const QList<QStringList> &rows,
                  const QStringList &summaryLines = QStringList(),
                  QString *err = nullptr);

// 弹保存对话框后写文件(默认落到用户「下载/文档」目录下的 suggestedName)。
// 成功返回 true, 用户取消或写失败返回 false(出错时会弹提示)。
bool saveCsvWithDialog(QWidget *parent, const QString &suggestedName,
                       const QStringList &header,
                       const QList<QStringList> &rows,
                       const QStringList &summaryLines = QStringList());

// 非 CSV 的纯文本落地(系统运行日志下载用), 返回目标路径; 取消返回空。
QString saveTextFileWithDialog(QWidget *parent, const QString &suggestedName,
                               const QString &content);

#endif // CSVUTIL_H
