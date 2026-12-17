#include "settingspage.h"

#include <QApplication>
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFile>
#include <QFileInfo>
#include <QGroupBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QVBoxLayout>

// 默认参数
namespace {
const int    kDefCycle  = 1500;    // 检测节拍 ms
const int    kDefOkRate = 88;      // 模拟合格率 %
const double kDefFNom   = 85.0;    // 法兰外径公称 mm
const double kDefFTol   = 0.05;    // 法兰公差 mm
const double kDefPNom   = 120.0;   // 垫板长度公称 mm
const double kDefPTol   = 0.10;    // 垫板公差 mm
const int    kDefSpcStreak = 5;    // 连续 NG 停机阈值(0=关闭)
const int    kDefSpcYield  = 0;    // 班次良率下限 %(0=关闭)
}

SettingsPage::SettingsPage(QWidget *parent) : QWidget(parent)
{
    buildUi();
    load();
}

void SettingsPage::buildUi()
{
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(8);

    // 改为两列: 1024×600 下四个分组纵向排不开, 横排后每列各两格, 高度宽松
    QHBoxLayout *cols = new QHBoxLayout;
    cols->setSpacing(10);
    QVBoxLayout *left = new QVBoxLayout;
    QVBoxLayout *right = new QVBoxLayout;
    left->setSpacing(8);
    right->setSpacing(8);

    // —— 检测参数 ——
    QGroupBox *gbRun = new QGroupBox(tr("检测参数"));
    QGridLayout *g1 = new QGridLayout(gbRun);
    g1->setHorizontalSpacing(10);
    g1->setColumnStretch(1, 1);
    g1->setColumnStretch(3, 1);

    m_cycle = new QSpinBox;
    m_cycle->setRange(300, 10000);
    m_cycle->setSingleStep(100);
    m_cycle->setSuffix(tr(" ms"));
    m_okRate = new QSpinBox;
    m_okRate->setRange(1, 100);
    m_okRate->setSuffix(tr(" %"));

    g1->addWidget(new QLabel(tr("检测节拍 (模拟)")), 0, 0);
    g1->addWidget(m_cycle, 0, 1);
    g1->addWidget(new QLabel(tr("模拟合格率")), 0, 2);
    g1->addWidget(m_okRate, 0, 3);

    QLabel *tip1 = new QLabel(tr("节拍为模拟生产速度; 接入真实相机后由硬件触发信号决定。"));
    tip1->setObjectName("caption");
    tip1->setWordWrap(true);
    g1->addWidget(tip1, 1, 0, 1, 4);

    // —— 尺寸公差 ——
    QGroupBox *gbDim = new QGroupBox(tr("尺寸公差 (mm)"));
    QGridLayout *g2 = new QGridLayout(gbDim);
    g2->setHorizontalSpacing(10);
    g2->setColumnStretch(1, 1);
    g2->setColumnStretch(3, 1);

    auto makeDouble = [](double min, double max, int dec) {
        QDoubleSpinBox *sb = new QDoubleSpinBox;
        sb->setRange(min, max);
        sb->setDecimals(dec);
        sb->setSingleStep(dec >= 3 ? 0.005 : 0.5);
        return sb;
    };
    m_fNom = makeDouble(10.0, 500.0, 2);
    m_fTol = makeDouble(0.001, 5.0, 3);
    m_pNom = makeDouble(10.0, 1000.0, 2);
    m_pTol = makeDouble(0.001, 5.0, 3);

    g2->addWidget(new QLabel(tr("法兰外径 Ø")), 0, 0);
    g2->addWidget(m_fNom, 0, 1);
    g2->addWidget(new QLabel(tr("法兰公差 ±")), 0, 2);
    g2->addWidget(m_fTol, 0, 3);
    g2->addWidget(new QLabel(tr("垫板长度 L")), 1, 0);
    g2->addWidget(m_pNom, 1, 1);
    g2->addWidget(new QLabel(tr("垫板公差 ±")), 1, 2);
    g2->addWidget(m_pTol, 1, 3);

    left->addWidget(gbRun);
    left->addWidget(gbDim);
    left->addStretch(1);

    // —— 质量停机 (SPC) ——
    QGroupBox *gbQa = new QGroupBox(tr("质量停机与追溯"));
    QGridLayout *g4 = new QGridLayout(gbQa);
    g4->setHorizontalSpacing(10);
    g4->setColumnStretch(1, 1);

    m_spcStreak = new QSpinBox;
    m_spcStreak->setRange(0, 50);
    m_spcStreak->setSpecialValueText(tr("关闭"));
    m_spcStreak->setSuffix(tr(" 件"));
    m_spcStreak->setToolTip(tr("连续多少个 NG 自动停机待确认; 0 表示不做该项管控"));

    m_spcYield = new QSpinBox;
    m_spcYield->setRange(0, 100);
    m_spcYield->setSpecialValueText(tr("关闭"));
    m_spcYield->setSuffix(tr(" %"));
    m_spcYield->setToolTip(tr("本班良率低于该值自动停机(累计满 20 件后才判断); 0 表示关闭"));

    m_editOperator = new QLineEdit;
    m_editOperator->setPlaceholderText(tr("工号 / 姓名, 写入交班报表"));
    m_editOperator->setMaxLength(24);

    g4->addWidget(new QLabel(tr("连续 NG 停机")), 0, 0);
    g4->addWidget(m_spcStreak, 0, 1);
    g4->addWidget(new QLabel(tr("班次良率下限")), 1, 0);
    g4->addWidget(m_spcYield, 1, 1);
    g4->addWidget(new QLabel(tr("操作员")), 2, 0);
    g4->addWidget(m_editOperator, 2, 1);

    QLabel *tip2 = new QLabel(tr("停机后需人工确认再点「启动检测」; 每次换班自动生成一份班次报表。"));
    tip2->setObjectName("caption");
    tip2->setWordWrap(true);
    g4->addWidget(tip2, 3, 0, 1, 2);

    // —— 外设与集成 ——
    QGroupBox *gbDev = new QGroupBox(tr("外设与集成"));
    QGridLayout *g3 = new QGridLayout(gbDev);
    g3->setHorizontalSpacing(10);
    g3->setColumnStretch(1, 1);
    m_editCam = new QLineEdit(QStringLiteral("CAM-01"));
    m_sound = new QCheckBox(tr("NG 蜂鸣报警 (需安装 QtMultimedia, 见 README)"));
    m_autoStart = new QCheckBox(tr("程序启动后自动开始检测"));
    g3->addWidget(new QLabel(tr("相机编号")), 0, 0);
    g3->addWidget(m_editCam, 0, 1);
    g3->addWidget(m_sound, 1, 0, 1, 2);
    g3->addWidget(m_autoStart, 2, 0, 1, 2);

    m_mesEnabled = new QCheckBox(tr("启用 MES 上报 (需 CONFIG+=with_mes 编译)"));
    m_editMes = new QLineEdit;
    m_editMes->setPlaceholderText(QStringLiteral("http://192.168.1.10:8080/api/inspection"));
    g3->addWidget(m_mesEnabled, 3, 0, 1, 2);
    g3->addWidget(new QLabel(tr("MES 地址")), 4, 0);
    g3->addWidget(m_editMes, 4, 1);

    right->addWidget(gbQa);
    right->addWidget(gbDev);
    right->addStretch(1);

    cols->addLayout(left, 1);
    cols->addLayout(right, 1);

    QLabel *note = new QLabel(tr(
        "集成说明: 相机见 README 4.1 (camera_thread); 算法接入点 generatePart(); "
        "PLC 剔除见 4.3 (modbus_output); MES 上报需 ./build.sh with_mes。"));
    note->setObjectName("caption");
    note->setWordWrap(true);

    // —— 按钮 ——
    QHBoxLayout *btns = new QHBoxLayout;
    QPushButton *btnExportCfg = new QPushButton(tr("导出配置"));
    QPushButton *btnImportCfg = new QPushButton(tr("导入配置"));
    QPushButton *btnSave = new QPushButton(tr("保存并应用"));
    btnSave->setObjectName(QStringLiteral("btnRun"));
    QPushButton *btnDefault = new QPushButton(tr("恢复默认"));
    btns->addWidget(btnExportCfg);
    btns->addWidget(btnImportCfg);
    btns->addStretch();
    btns->addWidget(btnDefault);
    btns->addWidget(btnSave);
    connect(btnSave, &QPushButton::clicked, this, &SettingsPage::save);
    connect(btnDefault, &QPushButton::clicked, this, &SettingsPage::resetDefault);
    connect(btnExportCfg, &QPushButton::clicked, this, &SettingsPage::exportCfg);
    connect(btnImportCfg, &QPushButton::clicked, this, &SettingsPage::importCfg);

    root->addLayout(cols, 1);
    root->addWidget(note);
    root->addLayout(btns);

    // 关于信息(现场支持: 确认板上运行的是哪个构建)
    QLabel *about = new QLabel(tr("版本 %1 · Qt %2 · 编译于 %3")
            .arg(QApplication::applicationVersion(),
                 QString::fromLatin1(qVersion()),
                 QString::fromLatin1(__DATE__)));
    about->setObjectName("caption");
    about->setAlignment(Qt::AlignRight);
    root->addWidget(about);
}

void SettingsPage::load()
{
    QSettings s;
    m_cycle->setValue(s.value("cycleMs", kDefCycle).toInt());
    m_okRate->setValue(s.value("okRate", kDefOkRate).toInt());
    m_fNom->setValue(s.value("flangeNominal", kDefFNom).toDouble());
    m_fTol->setValue(s.value("flangeTol", kDefFTol).toDouble());
    m_pNom->setValue(s.value("plateNominal", kDefPNom).toDouble());
    m_pTol->setValue(s.value("plateTol", kDefPTol).toDouble());
    m_editCam->setText(s.value("camId", QStringLiteral("CAM-01")).toString());
    m_sound->setChecked(s.value("sound", false).toBool());
    m_autoStart->setChecked(s.value("autoStart", false).toBool());

    m_spcStreak->setValue(s.value("spcNgStreak", kDefSpcStreak).toInt());
    m_spcYield->setValue(s.value("spcYieldFloor", kDefSpcYield).toInt());
    m_editOperator->setText(s.value("operatorId").toString());
    m_editMes->setText(s.value("mesUrl").toString());
    m_mesEnabled->setChecked(s.value("mesEnabled", false).toBool());
}

void SettingsPage::save()
{
    QSettings s;
    s.setValue("cycleMs", m_cycle->value());
    s.setValue("okRate", m_okRate->value());
    s.setValue("flangeNominal", m_fNom->value());
    s.setValue("flangeTol", m_fTol->value());
    s.setValue("plateNominal", m_pNom->value());
    s.setValue("plateTol", m_pTol->value());
    s.setValue("camId", m_editCam->text());
    s.setValue("sound", m_sound->isChecked());
    s.setValue("autoStart", m_autoStart->isChecked());

    s.setValue("spcNgStreak", m_spcStreak->value());
    s.setValue("spcYieldFloor", m_spcYield->value());
    s.setValue("operatorId", m_editOperator->text().trimmed());
    s.setValue("mesUrl", m_editMes->text().trimmed());
    s.setValue("mesEnabled", m_mesEnabled->isChecked());

    emit applied();
}

void SettingsPage::resetDefault()
{
    m_cycle->setValue(kDefCycle);
    m_okRate->setValue(kDefOkRate);
    m_fNom->setValue(kDefFNom);
    m_fTol->setValue(kDefFTol);
    m_pNom->setValue(kDefPNom);
    m_pTol->setValue(kDefPTol);
    m_editCam->setText(QStringLiteral("CAM-01"));
    m_sound->setChecked(false);
    m_autoStart->setChecked(false);
    m_spcStreak->setValue(kDefSpcStreak);
    m_spcYield->setValue(kDefSpcYield);
    m_editOperator->clear();
    m_editMes->clear();
    m_mesEnabled->setChecked(false);
    save();
}

int SettingsPage::cycleMs() const { return m_cycle->value(); }

// 导出完整配置 ini(含统计快照, 供整机备份)
void SettingsPage::exportCfg()
{
    QSettings s;
    s.sync();
    const QString dst = QFileDialog::getSaveFileName(this, tr("导出配置"),
            tr("inspection-config.ini"), tr("配置文件 (*.ini)"));
    if (dst.isEmpty())
        return;
    // 同文件守卫: 目标即当前配置时拒绝操作, 防止 remove 掉活配置
    const QString cur = QFileInfo(s.fileName()).canonicalFilePath();
    const QString sel = QFileInfo(dst).canonicalFilePath();
    if (!cur.isEmpty() && cur == sel) {
        QMessageBox::information(this, tr("导出配置"),
                                 tr("目标就是当前配置文件, 无需导出。"));
        return;
    }
    QFile::remove(dst);
    if (QFile::copy(s.fileName(), dst))
        QMessageBox::information(this, tr("导出配置"),
                                 tr("已导出到:\n%1").arg(dst));
    else
        QMessageBox::warning(this, tr("导出配置"),
                             tr("导出失败, 请检查目标路径权限。"));
}

// 导入配置并立即应用; 剥离文件中的 stats/ 段——统计快照与工件编号
// 始终属于本机, 防止克隆他机配置导致编号重复
void SettingsPage::importCfg()
{
    QSettings s;
    s.sync();
    const QString src = QFileDialog::getOpenFileName(this, tr("导入配置"),
            QString(), tr("配置文件 (*.ini)"));
    if (src.isEmpty())
        return;
    // 同文件守卫: 选中当前配置自身时不做任何文件操作(先删后复制会损毁配置)
    const QString cur = QFileInfo(s.fileName()).canonicalFilePath();
    const QString sel = QFileInfo(src).canonicalFilePath();
    if (!cur.isEmpty() && cur == sel) {
        QMessageBox::information(this, tr("导入配置"),
                                 tr("选择的就是当前配置文件, 无需导入。"));
        return;
    }
    QFile::remove(s.fileName());
    if (!QFile::copy(src, s.fileName())) {
        QMessageBox::warning(this, tr("导入配置"), tr("导入失败, 请重试。"));
        return;
    }
    s.sync();
    const QStringList keys = s.allKeys();
    for (const QString &k : keys) {
        if (k.startsWith(QStringLiteral("stats/")))
            s.remove(k);
    }
    s.sync();
    load();
    emit applied();
    QMessageBox::information(this, tr("导入配置"),
                             tr("配置已导入并应用(统计快照保留本机)。"));
}

bool SettingsPage::soundEnabled() const { return m_sound->isChecked(); }
int SettingsPage::okRate() const { return m_okRate->value(); }
bool SettingsPage::autoStart() const { return m_autoStart->isChecked(); }
double SettingsPage::flangeNominal() const { return m_fNom->value(); }
double SettingsPage::flangeTol() const { return m_fTol->value(); }
double SettingsPage::plateNominal() const { return m_pNom->value(); }
double SettingsPage::plateTol() const { return m_pTol->value(); }
QString SettingsPage::camId() const { return m_editCam->text(); }

int SettingsPage::spcNgStreak() const { return m_spcStreak->value(); }
int SettingsPage::spcYieldFloor() const { return m_spcYield->value(); }
QString SettingsPage::operatorId() const { return m_editOperator->text().trimmed(); }
QString SettingsPage::mesUrl() const { return m_editMes->text().trimmed(); }
bool SettingsPage::mesEnabled() const { return m_mesEnabled->isChecked(); }
