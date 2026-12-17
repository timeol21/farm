#ifndef SETTINGSPAGE_H
#define SETTINGSPAGE_H

#include <QWidget>
#include <QString>

class QCheckBox;
class QDoubleSpinBox;
class QLineEdit;
class QSpinBox;

// 参数设置页: QSettings 持久化, 保存后发 applied() 由主窗口即时应用
class SettingsPage : public QWidget
{
    Q_OBJECT

public:
    explicit SettingsPage(QWidget *parent = nullptr);

    int cycleMs() const;
    int okRate() const;
    bool soundEnabled() const;
    bool autoStart() const;
    double flangeNominal() const;
    double flangeTol() const;
    double plateNominal() const;
    double plateTol() const;
    QString camId() const;

    // 质量停机(SPC): 0 表示关闭该规则
    int spcNgStreak() const;
    int spcYieldFloor() const;
    // 追溯与上报
    QString operatorId() const;
    QString mesUrl() const;
    bool mesEnabled() const;

signals:
    void applied();

private slots:
    void save();
    void resetDefault();
    void exportCfg();     // 导出完整配置 ini(备份/多机克隆)
    void importCfg();     // 导入配置并应用(自动剥离对方机器的统计快照)

private:
    void buildUi();
    void load();

    QSpinBox *m_cycle = nullptr;
    QSpinBox *m_okRate = nullptr;
    QDoubleSpinBox *m_fNom = nullptr;
    QDoubleSpinBox *m_fTol = nullptr;
    QDoubleSpinBox *m_pNom = nullptr;
    QDoubleSpinBox *m_pTol = nullptr;
    QLineEdit *m_editCam = nullptr;
    QCheckBox *m_sound = nullptr;
    QCheckBox *m_autoStart = nullptr;

    QSpinBox *m_spcStreak = nullptr;      // 连续 NG 停机阈值(0=关闭)
    QSpinBox *m_spcYield = nullptr;       // 班次良率下限 %(0=关闭)
    QLineEdit *m_editOperator = nullptr;  // 操作员工号(写入交班报表)
    QLineEdit *m_editMes = nullptr;       // MES 上报地址
    QCheckBox *m_mesEnabled = nullptr;
};

#endif // SETTINGSPAGE_H
