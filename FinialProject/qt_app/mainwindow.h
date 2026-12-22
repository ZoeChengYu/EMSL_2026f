#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QProgressBar>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QComboBox>
#include <QCheckBox>
#include <QTimer>

#include "hw_interface.h"
#include "system_state.h"

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    MainWindow(SharedSystemState& state, HardwareInterface& hw, QWidget* parent = nullptr);
    ~MainWindow() override;

private slots:
    void onUiTick();
    void onModeHome();
    void onModeTheater();
    void onModeAway();
    void onModeVaultUnlock();
    void onVaultLockReset();
    void onSubmitPassword();
    void onRefreshBlackBox();
    void onClearBlackBox();
    void onToggleCamera(bool checked);

private:
    SharedSystemState& state_;
    HardwareInterface& hw_;

    QTimer* ui_timer_ = nullptr;

    // Status header
    QLabel* lbl_drv_status_ = nullptr;
    QLabel* lbl_srv_status_ = nullptr;
    QLabel* lbl_banner_msg_ = nullptr;

    // Data inputs
    QLineEdit* edit_password_ = nullptr;
    QSpinBox* spin_dusk_ = nullptr;
    QComboBox* combo_badge_ = nullptr;
    QLineEdit* edit_server_host_ = nullptr;

    // Digital outputs
    QLabel* lbl_mode_ = nullptr;
    QLabel* lbl_door_ = nullptr;
    QLabel* lbl_alarm_ = nullptr;
    QLabel* lbl_led_[4] = {nullptr, nullptr, nullptr, nullptr};

    // Photoresistor MCP3008
    QProgressBar* bar_adc_ = nullptr;
    QLabel* lbl_adc_info_ = nullptr;

    // Camera & AI
    QLabel* lbl_camera_ = nullptr;
    QLabel* lbl_ai_info_ = nullptr;
    QPushButton* btn_cam_toggle_ = nullptr;
    QCheckBox* chk_auto_cam_ = nullptr;

    // Black Box System Log
    QPlainTextEdit* txt_blackbox_ = nullptr;

    void setupUi();
    void applyDarkTheme();
};

#endif // MAINWINDOW_H
