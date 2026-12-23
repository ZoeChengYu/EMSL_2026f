#include "mainwindow.h"

#include <QGroupBox>
#include <QHBoxLayout>
#include <QImage>
#include <QInputDialog>
#include <QPixmap>
#include <QTabWidget>
#include <QVBoxLayout>
#include <opencv2/imgproc.hpp>

MainWindow::MainWindow(SharedSystemState& state, HardwareInterface& hw, QWidget* parent)
    : QMainWindow(parent), state_(state), hw_(hw) {
    setupUi();
    applyDarkTheme();

    ui_timer_ = new QTimer(this);
    connect(ui_timer_, &QTimer::timeout, this, &MainWindow::onUiTick);
    ui_timer_->start(60); // ~16 FPS UI refresh

    onRefreshBlackBox();
}

MainWindow::~MainWindow() {
    state_.running.store(false);
}

void MainWindow::applyDarkTheme() {
    setStyleSheet(
        "QMainWindow { background-color: #0f172a; color: #f1f5f9; }"
        "QGroupBox { border: 1px solid #334155; border-radius: 8px; margin-top: 10px; padding-top: 14px; font-weight: bold; color: #cbd5e1; }"
        "QGroupBox::title { subcontrol-origin: margin; left: 10px; padding: 0 4px; }"
        "QLabel { color: #e2e8f0; }"
        "QPushButton { background-color: #1e293b; color: #f8fafc; border: 1px solid #475569; border-radius: 6px; padding: 8px 12px; font-weight: bold; }"
        "QPushButton:hover { background-color: #334155; }"
        "QPushButton:pressed { background-color: #0284c7; }"
        "QLineEdit, QSpinBox, QComboBox { background-color: #1e293b; color: #f8fafc; border: 1px solid #475569; border-radius: 5px; padding: 5px; }"
        "QPlainTextEdit { background-color: #020617; color: #38bdf8; border: 1px solid #334155; font-family: monospace; font-size: 12px; }"
        "QTabWidget::pane { border: 1px solid #334155; border-radius: 6px; }"
        "QTabBar::tab { background: #1e293b; color: #94a3b8; padding: 8px 16px; border-top-left-radius: 6px; border-top-right-radius: 6px; }"
        "QTabBar::tab:selected { background: #0284c7; color: #ffffff; }"
    );
}

void MainWindow::setupUi() {
    setWindowTitle("阿爾法智慧宅「夜幕守護計畫」— 嵌入式智慧居家終端系統");
    resize(1200, 740);

    auto* central = new QWidget(this);
    setCentralWidget(central);
    auto* root = new QVBoxLayout(central);

    // Header bar
    auto* hdr = new QHBoxLayout();
    auto* title = new QLabel("阿爾法智慧宅 · 夜幕守護計畫 (Alpha Smart Home)", this);
    title->setStyleSheet("font-size: 18px; font-weight: bold; color: #38bdf8;");
    lbl_drv_status_ = new QLabel(this);
    lbl_srv_status_ = new QLabel(this);
    hdr->addWidget(title);
    hdr->addStretch();
    hdr->addWidget(lbl_drv_status_);
    hdr->addWidget(lbl_srv_status_);
    root->addLayout(hdr);

    lbl_banner_msg_ = new QLabel("系統就緒", this);
    lbl_banner_msg_->setStyleSheet("background-color: #1e293b; border: 1px solid #334155; border-radius: 6px; padding: 6px 10px; color: #fde047;");
    root->addWidget(lbl_banner_msg_);

    // Main split
    auto* body = new QHBoxLayout();
    root->addLayout(body, 1);

    // ================= LEFT COLUMN =================
    auto* left_col = new QVBoxLayout();
    body->addLayout(left_col, 4);

    // 1. 4+ Scenario Shortcuts
    auto* grp_mode = new QGroupBox("快捷情境切換 (4+ 功能快捷鍵)", this);
    auto* mode_grid = new QHBoxLayout(grp_mode);
    auto* btn_home = new QPushButton("🏠 回家模式", this);
    auto* btn_theater = new QPushButton("🎬 劇院模式", this);
    auto* btn_away = new QPushButton("🛡 離家警戒", this);
    auto* btn_vault = new QPushButton("🔐 保險室解鎖", this);
    auto* btn_lock = new QPushButton("🔒 上鎖/解除警報", this);
    btn_vault->setStyleSheet("background-color: #0369a1; border-color: #38bdf8;");
    btn_lock->setStyleSheet("background-color: #7f1d1d; border-color: #ef4444;");

    connect(btn_home, &QPushButton::clicked, this, &MainWindow::onModeHome);
    connect(btn_theater, &QPushButton::clicked, this, &MainWindow::onModeTheater);
    connect(btn_away, &QPushButton::clicked, this, &MainWindow::onModeAway);
    connect(btn_vault, &QPushButton::clicked, this, &MainWindow::onModeVaultUnlock);
    connect(btn_lock, &QPushButton::clicked, this, &MainWindow::onVaultLockReset);

    mode_grid->addWidget(btn_home);
    mode_grid->addWidget(btn_theater);
    mode_grid->addWidget(btn_away);
    mode_grid->addWidget(btn_vault);
    mode_grid->addWidget(btn_lock);
    left_col->addWidget(grp_mode);

    // 2. Data Input
    auto* grp_input = new QGroupBox("資料輸入與參數設定 (Data Input)", this);
    auto* in_layout = new QVBoxLayout(grp_input);

    auto* pwd_row = new QHBoxLayout();
    pwd_row->addWidget(new QLabel("保險室密碼:", this));
    edit_password_ = new QLineEdit(this);
    edit_password_->setEchoMode(QLineEdit::Password);
    edit_password_->setPlaceholderText("輸入密碼 (預設 2026)");
    auto* btn_pwd_ok = new QPushButton("送出雙重驗證請求", this);
    connect(btn_pwd_ok, &QPushButton::clicked, this, &MainWindow::onSubmitPassword);
    pwd_row->addWidget(edit_password_, 1);
    pwd_row->addWidget(btn_pwd_ok);
    in_layout->addLayout(pwd_row);

    auto* cfg_row = new QHBoxLayout();
    cfg_row->addWidget(new QLabel("黃昏門檻:", this));
    spin_dusk_ = new QSpinBox(this);
    spin_dusk_->setRange(50, 1000);
    spin_dusk_->setValue(400);
    connect(spin_dusk_, QOverload<int>::of(&QSpinBox::valueChanged), [this](int v) {
        std::lock_guard<std::mutex> lk(state_.state_mutex);
        state_.dusk_threshold = v;
    });
    cfg_row->addWidget(spin_dusk_);

    cfg_row->addWidget(new QLabel("識別證顏色:", this));
    combo_badge_ = new QComboBox(this);
    combo_badge_->addItems({"藍色 (BLUE)", "綠色 (GREEN)", "黃色 (YELLOW)", "紅色 (RED)"});
    connect(combo_badge_, QOverload<int>::of(&QComboBox::currentIndexChanged), [this](int idx) {
        std::lock_guard<std::mutex> lk(state_.state_mutex);
        state_.target_badge_color = static_cast<BadgeColor>(idx);
    });
    cfg_row->addWidget(combo_badge_);

    cfg_row->addWidget(new QLabel("伺服器IP:", this));
    edit_server_host_ = new QLineEdit("127.0.0.1", this);
    connect(edit_server_host_, &QLineEdit::textChanged, [this](const QString& s) {
        std::lock_guard<std::mutex> lk(state_.state_mutex);
        state_.server_host = s.trimmed().toStdString();
    });
    cfg_row->addWidget(edit_server_host_);
    in_layout->addLayout(cfg_row);
    left_col->addWidget(grp_input);

    // 3. Digital Signal Outputs
    auto* grp_out = new QGroupBox("數位訊號輸出狀態 (Digital Signal Output)", this);
    auto* out_layout = new QVBoxLayout(grp_out);

    auto* room_row = new QHBoxLayout();
    lbl_mode_ = new QLabel("情境: HOME", this);
    lbl_door_ = new QLabel("門鎖: 上鎖 (LOCKED)", this);
    lbl_alarm_ = new QLabel("警報: 正常", this);
    room_row->addWidget(lbl_mode_);
    room_row->addWidget(lbl_door_);
    room_row->addWidget(lbl_alarm_);
    out_layout->addLayout(room_row);

    auto* led_row = new QHBoxLayout();
    const char* led_titles[4] = {"LED1 綠 (系統)", "LED2 黃 (授權/調光)", "LED3 藍 (解鎖)", "LED4 紅 (警告)"};
    for (int i = 0; i < 4; ++i) {
        lbl_led_[i] = new QLabel(led_titles[i], this);
        lbl_led_[i]->setAlignment(Qt::AlignCenter);
        lbl_led_[i]->setStyleSheet("padding: 8px; border-radius: 6px; border: 1px solid #475569; background: #0f172a;");
        led_row->addWidget(lbl_led_[i]);
    }
    out_layout->addLayout(led_row);
    left_col->addWidget(grp_out);

    // 4. MCP3008 Photoresistor
    auto* grp_adc = new QGroupBox("MCP3008 光敏電阻環境感測", this);
    auto* adc_layout = new QVBoxLayout(grp_adc);
    bar_adc_ = new QProgressBar(this);
    bar_adc_->setRange(0, 1023);
    bar_adc_->setValue(500);
    lbl_adc_info_ = new QLabel("ADC: -- / 1023 (日間)", this);
    adc_layout->addWidget(bar_adc_);
    adc_layout->addWidget(lbl_adc_info_);
    left_col->addWidget(grp_adc);
    left_col->addStretch();

    // ================= RIGHT COLUMN (Tabs) =================
    auto* tabs = new QTabWidget(this);
    body->addWidget(tabs, 5);

    // Tab 1: Camera & AI
    auto* tab_cam = new QWidget(this);
    auto* cam_layout = new QVBoxLayout(tab_cam);
    auto* cam_ctrl = new QHBoxLayout();
    btn_cam_toggle_ = new QPushButton("啟動 Camera & AI 偵測", this);
    btn_cam_toggle_->setCheckable(true);
    connect(btn_cam_toggle_, &QPushButton::toggled, this, &MainWindow::onToggleCamera);

    chk_auto_cam_ = new QCheckBox("光敏觸發夜間模式時自動啟動 Camera", this);
    chk_auto_cam_->setChecked(true);
    connect(chk_auto_cam_, &QCheckBox::toggled, [this](bool c) {
        std::lock_guard<std::mutex> lk(state_.state_mutex);
        state_.auto_camera_on_dusk = c;
    });
    cam_ctrl->addWidget(btn_cam_toggle_);
    cam_ctrl->addWidget(chk_auto_cam_);
    cam_ctrl->addStretch();
    cam_layout->addLayout(cam_ctrl);

    lbl_camera_ = new QLabel("攝影機待機中 (點擊上方按鈕或觸發夜間警戒後自動開啟)", this);
    lbl_camera_->setAlignment(Qt::AlignCenter);
    lbl_camera_->setMinimumSize(520, 360);
    lbl_camera_->setStyleSheet("background-color: #020617; border: 1px solid #334155; border-radius: 8px;");
    cam_layout->addWidget(lbl_camera_, 1);

    lbl_ai_info_ = new QLabel("AI 狀態: 待機", this);
    cam_layout->addWidget(lbl_ai_info_);
    tabs->addTab(tab_cam, "📹 即時視覺保全 (Camera + AI)");

    // Tab 2: Kernel Black Box System Log
    auto* tab_log = new QWidget(this);
    auto* log_layout = new QVBoxLayout(tab_log);
    auto* log_btns = new QHBoxLayout();
    auto* btn_read_log = new QPushButton("🔄 從 Kernel Driver (read) 讀取黑盒子紀錄", this);
    auto* btn_clr_log = new QPushButton("🗑 清除紀錄 (ioctl)", this);
    connect(btn_read_log, &QPushButton::clicked, this, &MainWindow::onRefreshBlackBox);
    connect(btn_clr_log, &QPushButton::clicked, this, &MainWindow::onClearBlackBox);
    log_btns->addWidget(btn_read_log);
    log_btns->addWidget(btn_clr_log);
    log_btns->addStretch();
    log_layout->addLayout(log_btns);

    txt_blackbox_ = new QPlainTextEdit(this);
    txt_blackbox_->setReadOnly(true);
    log_layout->addWidget(txt_blackbox_, 1);
    tabs->addTab(tab_log, "🗄 安全稽核黑盒子 (System Log)");
}

void MainWindow::onModeHome() {
    std::lock_guard<std::mutex> lk(state_.state_mutex);
    state_.mode = HomeMode::HOME;
    state_.alarm_active = false;
    state_.led_behaviors[0] = LedBehavior::STEADY;
    state_.led_behaviors[1] = LedBehavior::OFF;
    state_.led_behaviors[2] = state_.vault_locked ? LedBehavior::OFF : LedBehavior::STEADY;
    state_.led_behaviors[3] = LedBehavior::OFF;
    state_.status_message = "已切換至【回家模式】：系統正常運作";
}

void MainWindow::onModeTheater() {
    std::lock_guard<std::mutex> lk(state_.state_mutex);
    state_.mode = HomeMode::THEATER;
    state_.alarm_active = false;
    state_.led_behaviors[0] = LedBehavior::STEADY;
    state_.led_behaviors[1] = LedBehavior::STEADY;
    state_.led_behaviors[2] = state_.vault_locked ? LedBehavior::OFF : LedBehavior::STEADY;
    state_.led_behaviors[3] = LedBehavior::OFF;
    state_.status_message = "已切換至【劇院模式】：情境燈光開啟";
}

void MainWindow::onModeAway() {
    std::lock_guard<std::mutex> lk(state_.state_mutex);
    state_.mode = HomeMode::AWAY;
    state_.camera_requested = true;
    state_.led_behaviors[0] = LedBehavior::STEADY;
    state_.led_behaviors[1] = LedBehavior::OFF;
    state_.led_behaviors[2] = LedBehavior::OFF;
    state_.led_behaviors[3] = LedBehavior::BLINK_SLOW;
    state_.status_message = "已切換至【離家警戒】：AI 視覺與動態偵測已啟動";
}

void MainWindow::onModeVaultUnlock() {
    bool ok = false;
    QString pwd = QInputDialog::getText(this, "保險室解鎖 - 第一重驗證",
                                        "請輸入保險室密碼 (預設 2026):",
                                        QLineEdit::Password, "", &ok);
    if (!ok || pwd.isEmpty()) return;
    edit_password_->setText(pwd);
    onSubmitPassword();
}

void MainWindow::onSubmitPassword() {
    QString pwd = edit_password_->text();
    if (pwd.isEmpty()) {
        std::lock_guard<std::mutex> lk(state_.state_mutex);
        state_.status_message = "請先輸入保險室密碼！";
        return;
    }

    {
        std::lock_guard<std::mutex> lk(state_.state_mutex);
        state_.mode = HomeMode::VAULT;
        state_.pending_password = pwd.toStdString();
        state_.vault_state = VaultAuthState::WAITING_REMOTE;
        state_.auth_request_trigger = true;
        state_.camera_requested = true; // Ensure AI visual check is active
        state_.led_behaviors[0] = LedBehavior::STEADY;
        state_.led_behaviors[1] = LedBehavior::BLINK_SLOW; // Yellow blinking = waiting remote auth
        state_.led_behaviors[3] = LedBehavior::OFF;
        state_.status_message = "密碼已提交，等待遠端手機網頁按下「Authorize」授權...";
    }
}

void MainWindow::onVaultLockReset() {
    hw_.vaultLock();
    {
        std::lock_guard<std::mutex> lk(state_.state_mutex);
        state_.vault_locked = true;
        state_.vault_state = VaultAuthState::LOCKED;
        state_.alarm_active = false;
        state_.auth_reset_trigger = true;
        state_.led_behaviors[0] = LedBehavior::STEADY;
        state_.led_behaviors[1] = LedBehavior::OFF;
        state_.led_behaviors[2] = LedBehavior::OFF;
        state_.led_behaviors[3] = LedBehavior::OFF;
        state_.status_message = "保險室已上鎖，警報已解除 (已寫入黑盒子)";
    }
    onRefreshBlackBox();
}

void MainWindow::onToggleCamera(bool checked) {
    std::lock_guard<std::mutex> lk(state_.state_mutex);
    state_.camera_requested = checked;
    btn_cam_toggle_->setText(checked ? "關閉 Camera" : "啟動 Camera & AI 偵測");
}

void MainWindow::onRefreshBlackBox() {
    std::string log_text = hw_.readBlackBoxLog();
    txt_blackbox_->setPlainText(QString::fromStdString(log_text));
}

void MainWindow::onClearBlackBox() {
    hw_.clearBlackBoxLog();
    onRefreshBlackBox();
}

void MainWindow::onUiTick() {
    HomeMode mode;
    VaultAuthState vstate;
    bool vlocked, alarm, night, cam_req, cam_act, motion, badge, srv_ok;
    int adc, dusk, persons;
    double fps;
    bool leds[4];
    std::string msg;

    {
        std::lock_guard<std::mutex> lk(state_.state_mutex);
        mode = state_.mode;
        vstate = state_.vault_state;
        vlocked = state_.vault_locked;
        alarm = state_.alarm_active;
        night = state_.night_mode;
        cam_req = state_.camera_requested;
        cam_act = state_.camera_active;
        motion = state_.ai_motion_detected;
        badge = state_.ai_badge_detected;
        persons = state_.ai_person_count;
        fps = state_.ai_fps;
        adc = state_.adc_value;
        dusk = state_.dusk_threshold;
        srv_ok = state_.server_connected;
        msg = state_.status_message;
        for (int i = 0; i < 4; ++i) leds[i] = state_.led_physical[i];
    }

    // Auto-refresh Black Box System Log when vault_state changes
    static VaultAuthState last_vstate = VaultAuthState::LOCKED;
    if (vstate != last_vstate) {
        last_vstate = vstate;
        if (vstate == VaultAuthState::UNLOCKED || vstate == VaultAuthState::DENIED) {
            onRefreshBlackBox();
        }
    }

    // Header indicators
    lbl_drv_status_->setText(
        QString("驅動: %1 | ADC: %2")
            .arg(hw_.isSmartHomeDriverOpen() ? "TX2 Kernel" : "Sim")
            .arg(hw_.isAdcDriverOpen() ? "MCP3008" : "Sim"));
    lbl_srv_status_->setText(srv_ok ? " | 遠端伺服器: 🟢 已連線" : " | 遠端伺服器: 🔴 未連線");
    lbl_banner_msg_->setText(QString::fromStdString(msg));

    // Digital outputs
    lbl_mode_->setText(QString("情境: %1").arg(homeModeName(mode)));
    if (!vlocked) {
        lbl_door_->setText("門鎖: 🔓 已解鎖 (UNLOCKED)");
        lbl_door_->setStyleSheet("color: #4ade80; font-weight: bold;");
    } else if (vstate == VaultAuthState::WAITING_REMOTE) {
        lbl_door_->setText("門鎖: ⏳ 等待遠端授權...");
        lbl_door_->setStyleSheet("color: #facc15; font-weight: bold;");
    } else {
        lbl_door_->setText("門鎖: 🔒 上鎖 (LOCKED)");
        lbl_door_->setStyleSheet("color: #f87171; font-weight: bold;");
    }

    bool any_alarm = alarm || (mode == HomeMode::AWAY && motion);
    lbl_alarm_->setText(any_alarm ? "警報: 🚨 異常觸發" : "警報: ✅ 正常");
    lbl_alarm_->setStyleSheet(any_alarm ? "color: #ef4444; font-weight: bold;" : "color: #4ade80;");

    const char* on_styles[4] = {
        "padding:8px; border-radius:6px; border:2px solid #22c55e; background:#14532d; color:#86efac; font-weight:bold;",
        "padding:8px; border-radius:6px; border:2px solid #eab308; background:#713f12; color:#fef08a; font-weight:bold;",
        "padding:8px; border-radius:6px; border:2px solid #3b82f6; background:#1e3a8a; color:#bfdbfe; font-weight:bold;",
        "padding:8px; border-radius:6px; border:2px solid #ef4444; background:#7f1d1d; color:#fecaca; font-weight:bold;"
    };
    const char* off_style = "padding:8px; border-radius:6px; border:1px solid #475569; background:#0f172a; color:#64748b;";
    for (int i = 0; i < 4; ++i) {
        lbl_led_[i]->setStyleSheet(leds[i] ? on_styles[i] : off_style);
    }

    // ADC
    bar_adc_->setValue(adc);
    lbl_adc_info_->setText(QString("光敏數值: %1 / 1023 (門檻: %2) — %3")
                               .arg(adc).arg(dusk)
                               .arg(night ? "🌙 夜間模式 (自動調光中)" : "☀ 日間模式"));

    // Sync camera toggle button without re-triggering signal
    if (btn_cam_toggle_->isChecked() != cam_req) {
        btn_cam_toggle_->blockSignals(true);
        btn_cam_toggle_->setChecked(cam_req);
        btn_cam_toggle_->setText(cam_req ? "關閉 Camera" : "啟動 Camera & AI 偵測");
        btn_cam_toggle_->blockSignals(false);
    }

    // Update embedded Camera frame
    if (cam_act) {
        cv::Mat frame_copy;
        {
            std::lock_guard<std::mutex> lk(state_.frame_mutex);
            if (!state_.latest_frame.empty()) {
                frame_copy = state_.latest_frame.clone();
            }
        }
        if (!frame_copy.empty()) {
            cv::Mat rgb;
            cv::cvtColor(frame_copy, rgb, cv::COLOR_BGR2RGB);
            QImage qimg(rgb.data, rgb.cols, rgb.rows, static_cast<int>(rgb.step), QImage::Format_RGB888);
            lbl_camera_->setPixmap(QPixmap::fromImage(qimg).scaled(
                lbl_camera_->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
        }
        lbl_ai_info_->setText(QString("AI 偵測: 人數=%1 | 動態闖入=%2 | 合法識別證=%3 | FPS=%4")
                                  .arg(persons)
                                  .arg(motion ? "⚠ 是" : "否")
                                  .arg(badge ? "✅ 通過" : "❌ 未偵測")
                                  .arg(fps, 0, 'f', 1));
    } else {
        lbl_ai_info_->setText("AI 狀態: 攝影機待機中");
    }
}
