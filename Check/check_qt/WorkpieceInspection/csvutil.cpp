#include "csvutil.h"

#include <QTableWidget>
#include <QFileDialog>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QTextStream>
#include <QMessageBox>
#include <QHeaderView>
#include <QStandardPaths>
#include <QDateTime>

// 字段含逗号/引号/换行时加引号转义
static QString csvEscape(QString s)
{
    if (s.contains(QLatin1Char(',')) || s.contains(QLatin1Char('"'))
            || s.contains(QLatin1Char('\n'))) {
        s.replace(QLatin1Char('"'), QStringLiteral("\"\""));
        s.prepend(QLatin1Char('"'));
        s.append(QLatin1Char('"'));
    }
    return s;
}

// 导出默认目录: 优先「下载」, 其次「文档」, 都没有则用户主目录。
// 工人拔 U 盘/找文件时不用再翻层层目录。
static QString defaultExportDir()
{
    QString dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (dir.isEmpty() || !QDir(dir).exists())
        dir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    if (dir.isEmpty() || !QDir(dir).exists())
        dir = QDir::homePath();
    return dir;
}

bool writeCsvFile(const QString &path,
                  const QStringList &header,
                  const QList<QStringList> &rows,
                  const QStringList &summaryLines,
                  QString *err)
{
    if (path.isEmpty()) {
        if (err)
            *err = QObject::tr("文件路径为空。");
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) {
        if (err)
            *err = file.errorString();
        return false;
    }

    QTextStream ts(&file);
    ts.setCodec("UTF-8");
    ts.setGenerateByteOrderMark(true);   // 带 BOM, Excel 打开中文不乱码

    if (!header.isEmpty()) {
        for (int c = 0; c < header.size(); ++c)
            ts << csvEscape(header.at(c)) << (c == header.size() - 1 ? "\n" : ",");
    }
    for (int r = 0; r < rows.size(); ++r) {
        const QStringList &row = rows.at(r);
        for (int c = 0; c < row.size(); ++c)
            ts << csvEscape(row.at(c)) << (c == row.size() - 1 ? "\n" : ",");
        if (row.isEmpty())
            ts << "\n";
    }
    for (int i = 0; i < summaryLines.size(); ++i)
        ts << summaryLines.at(i) << "\n";

    file.close();
    return true;
}

bool exportTableToCsv(QWidget *parent, QTableWidget *table,
                      const QString &defaultFileName, bool visibleOnly,
                      const QStringList &summaryLines)
{
    int exportRows = table ? table->rowCount() : 0;
    if (visibleOnly) {
        exportRows = 0;
        for (int r = 0; r < table->rowCount(); ++r)
            if (!table->isRowHidden(r))
                ++exportRows;
    }
    if (exportRows == 0) {
        QMessageBox::information(parent, QObject::tr("导出"),
                                 visibleOnly
                                     ? QObject::tr("当前筛选下没有可导出的数据。\n请先在筛选中切换回「全部」。")
                                     : QObject::tr("没有可导出的数据。"));
        return false;
    }

    const QString path = QFileDialog::getSaveFileName(
                parent, QObject::tr("导出 CSV"),
                QDir(defaultExportDir()).absoluteFilePath(defaultFileName),
                QStringLiteral("CSV (*.csv)"));
    if (path.isEmpty())
        return false;   // 用户取消

    // 表格通道复用通用写入器, 保持 BOM 与转义口径一致
    QStringList header;
    for (int c = 0; c < table->columnCount(); ++c) {
        QTableWidgetItem *h = table->horizontalHeaderItem(c);
        header << (h ? h->text() : QString());
    }
    QList<QStringList> rows;
    rows.reserve(exportRows);
    for (int r = 0; r < table->rowCount(); ++r) {
        if (visibleOnly && table->isRowHidden(r))
            continue;
        QStringList row;
        row.reserve(table->columnCount());
        for (int c = 0; c < table->columnCount(); ++c) {
            QTableWidgetItem *it = table->item(r, c);
            row << (it ? it->text() : QString());
        }
        rows << row;
    }

    QString err;
    if (!writeCsvFile(path, header, rows, summaryLines, &err)) {
        QMessageBox::warning(parent, QObject::tr("导出失败"),
                             QObject::tr("无法写入文件:\n%1").arg(err));
        return false;
    }

    QMessageBox::information(parent, QObject::tr("导出成功"),
                             QObject::tr("已导出 %1 行到:\n%2").arg(exportRows).arg(path));
    return true;
}

bool saveCsvWithDialog(QWidget *parent, const QString &suggestedName,
                       const QStringList &header,
                       const QList<QStringList> &rows,
                       const QStringList &summaryLines)
{
    const QString path = QFileDialog::getSaveFileName(
                parent, QObject::tr("导出 CSV"),
                QDir(defaultExportDir()).absoluteFilePath(suggestedName),
                QStringLiteral("CSV (*.csv)"));
    if (path.isEmpty())
        return false;

    QString err;
    if (!writeCsvFile(path, header, rows, summaryLines, &err)) {
        QMessageBox::warning(parent, QObject::tr("导出失败"),
                             QObject::tr("无法写入文件:\n%1").arg(err));
        return false;
    }
    QMessageBox::information(parent, QObject::tr("导出成功"),
                             QObject::tr("已导出到:\n%1").arg(path));
    return true;
}

QString saveTextFileWithDialog(QWidget *parent, const QString &suggestedName,
                               const QString &content)
{
    const QString path = QFileDialog::getSaveFileName(
                parent, QObject::tr("另存为"),
                QDir(defaultExportDir()).absoluteFilePath(suggestedName),
                QObject::tr("文本文件 (*.log *.txt);;所有文件 (*)"));
    if (path.isEmpty())
        return QString();

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) {
        QMessageBox::warning(parent, QObject::tr("保存失败"),
                             QObject::tr("无法写入文件:\n%1").arg(file.errorString()));
        return QString();
    }
    QTextStream ts(&file);
    ts.setCodec("UTF-8");
    ts.setGenerateByteOrderMark(true);
    ts << content;
    file.close();
    return path;
}
