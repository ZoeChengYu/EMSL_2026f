#include "mainwindow.h"
#include "actions.h"

#include <QComboBox>
#include <QDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QSlider>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

// 畫面樣式。@ 開頭的顏色分成白天與晚上兩組，由 applyTheme 填入
static const char* STYLE = R"(
* { font-family: "Noto Sans CJK TC"; font-size: 15px; color: @ink; outline: none; }
QMainWindow, QDialog { background: @bg; }
QFrame#card { background: @card; border-radius: 16px; }
QLabel#appname { font-size: 21px; font-weight: bold; }
QLabel#heading { font-size: 18px; font-weight: bold; }
QLabel#value { font-size: 32px; font-weight: bold; }
QLabel#leds { font-size: 17px; }
QLabel#note { font-size: 13px; color: @sub; }
QLabel#video { background: #0B0F20; border-radius: 10px; color: #9AA4C4; }

QLabel#pill { font-size: 13px; padding: 5px 12px; border-radius: 13px; background: @card; color: @sub; }
QLabel#pill[state="on"] { color: #FFFFFF; background: #2B8A5A; }

QLabel#step { padding: 8px 2px 0px 2px; border-top: 5px solid @line; color: @sub; }
QLabel#step[state="now"] { border-top: 5px solid #F5A524; color: @ink; font-weight: bold; }
QLabel#step[state="done"] { border-top: 5px solid #3B6FE0; color: @ink; font-weight: bold; }

QPushButton { min-height: 26px; padding: 9px 14px; border: none; border-radius: 12px;
              background: @field; font-weight: bold; }
QPushButton:hover { background: @line; }
QPushButton:disabled { color: @off; }
QPushButton#mode { min-height: 44px; border-radius: 16px; background: @card; }
QPushButton#mode:hover { background: @line; }
QPushButton#mode:checked { background: @ink; color: @card; }
QPushButton#primary { min-height: 44px; border-radius: 16px; background: #F5A524; color: #1B2340; }
QPushButton#primary:hover { background: #FFB840; }
QPushButton#primary:disabled { background: @card; color: @off; }
QPushButton#key { min-width: 76px; min-height: 44px; font-size: 22px; background: @card; }
QPushButton#key:hover { background: @line; }
QDialog QPushButton#primary { font-size: 20px; }
QPushButton[state="alarm"] { background: #E0483E; color: #FFFFFF; }

QLineEdit, QComboBox { min-height: 24px; padding: 7px 10px; border: 1px solid @line; border-radius: 10px;
                       background: @field; }
QLineEdit#password { font-size: 26px; min-height: 40px; }
QComboBox::drop-down { border: none; width: 30px; }
QComboBox QAbstractItemView { background: @card; selection-background-color: @line; }
QCheckBox { spacing: 8px; }
QCheckBox::indicator { width: 16px; height: 16px; border: 2px solid @sub; border-radius: 6px; }
QCheckBox::indicator:checked { border-color: #3B6FE0; background: #3B6FE0; }
QSlider::groove:horizontal { height: 6px; border-radius: 3px; background: @line; }
QSlider::sub-page:horizontal { border-radius: 3px; background: #F5A524; }
QSlider::handle:horizontal { width: 20px; margin: -7px 0px; border-radius: 10px; background: #F5A524; }
QTabWidget::pane { border: none; border-radius: 16px; background: @card; }
QTabBar::tab { padding: 8px 18px; margin-right: 4px; color: @sub; font-weight: bold;
               background: transparent; border: none; border-bottom: 3px solid transparent; }
QTabBar::tab:selected { color: @ink; border-bottom: 3px solid #F5A524; }
QTableWidget { background: @card; border: none; font-size: 13px; }
QHeaderView::section { background: @card; border: none; padding: 6px; color: @sub; font-size: 13px; }
QTableCornerButton::section { background: @card; border: none; }
)";

// 設定樣式用的狀態（on、now、done、alarm），並讓 Qt 重新套用樣式
static void setLook(QWidget* widget, const char* state) {
    if (widget->property("state").toString() == state) return;
    widget->setProperty("state", state);
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
}

// 建立文字標籤，name 對應樣式表中的名稱
static QLabel* makeLabel(const QString& text, const char* name) {
    auto* label = new QLabel(text);
    label->setObjectName(name);
    return label;
}

// 排好整個畫面：上方標題列，左邊房子與情境，右邊保險室與分頁
MainWindow::MainWindow(HomeState& home, Hardware& hw) : home_(home), hw_(hw) {
    setWindowTitle("阿爾法智慧宅");
    resize(1280, 760);

    auto* root = new QWidget;
    auto* page = new QVBoxLayout(root);
    page->setContentsMargins(22, 16, 22, 22);
    page->setSpacing(14);
    setCentralWidget(root);

    // 標題列與連線狀態
    auto* header = new QHBoxLayout;
    header->setSpacing(8);
    header->addWidget(makeLabel("阿爾法智慧宅", "appname"));
    header->addStretch(1);
    header->addWidget(driver_pill_ = makeLabel("驅動程式", "pill"));
    header->addWidget(light_pill_ = makeLabel("光感測器", "pill"));
    header->addWidget(server_pill_ = makeLabel("手機連線", "pill"));
    header->addWidget(camera_pill_ = makeLabel("鏡頭", "pill"));
    page->addLayout(header);

    auto* body = new QHBoxLayout;
    body->setSpacing(18);
    page->addLayout(body, 1);

    // 左邊：房子
    auto* left = new QVBoxLayout;
    left->setSpacing(14);
    left->addWidget(house_ = new HouseView, 1);

    // 左邊：四個快捷鍵，也可以按鍵盤 F1~F4
    auto* shortcuts = new QHBoxLayout;
    shortcuts->setSpacing(12);
    const char* mode_names[] = {"回家模式　F1", "劇院模式　F2", "離家警戒　F3"};
    for (int i = 0; i < 3; i++) {
        mode_buttons_[i] = new QPushButton(mode_names[i]);
        mode_buttons_[i]->setObjectName("mode");
        mode_buttons_[i]->setCheckable(true);
        mode_buttons_[i]->setShortcut(QKeySequence(Qt::Key_F1 + i));
        connect(mode_buttons_[i], &QPushButton::clicked, [this, i] { setMode(home_, HomeMode(i)); });
        shortcuts->addWidget(mode_buttons_[i], 1);
    }
    unlock_button_ = new QPushButton("保險室解鎖　F4");
    unlock_button_->setObjectName("primary");
    unlock_button_->setShortcut(QKeySequence(Qt::Key_F4));
    connect(unlock_button_, &QPushButton::clicked, [this] { askPassword(); });
    shortcuts->addWidget(unlock_button_, 1);
    left->addLayout(shortcuts);

    // 左邊：感測器與燈號
    auto* sensors = new QHBoxLayout;
    sensors->setSpacing(12);
    auto addSensor = [&](const char* name, QLabel*& value, QLabel*& note) {
        auto* card = new QFrame;
        card->setObjectName("card");
        auto* box = new QVBoxLayout(card);
        box->setContentsMargins(18, 14, 18, 14);
        box->setSpacing(2);
        box->addWidget(makeLabel(name, "note"));
        box->addWidget(value = makeLabel("--", "value"));
        box->addWidget(note = makeLabel("", "note"));
        sensors->addWidget(card, 1);
    };
    addSensor("光線", light_value_, light_note_);
    QLabel* led_note;
    addSensor("燈號", leds_, led_note);
    leds_->setObjectName("leds");
    led_note->setText("與實體 LED 同步");
    left->addLayout(sensors);
    body->addLayout(left, 5);

    // 右邊
    auto* right = new QVBoxLayout;
    right->setSpacing(14);
    right->addWidget(makeVaultCard());
    right->addWidget(makeTabs(), 1);
    body->addLayout(right, 3);

    applyTheme(false);
    auto* timer = new QTimer(this);
    connect(timer, &QTimer::timeout, [this] { refresh(); });
    timer->start(100);
}

// 保險室卡片：三重驗證進度，以及門和警報的控制
QWidget* MainWindow::makeVaultCard() {
    auto* card = new QFrame;
    card->setObjectName("card");
    auto* box = new QVBoxLayout(card);
    box->setContentsMargins(20, 18, 20, 20);
    box->setSpacing(14);
    box->addWidget(vault_title_ = makeLabel("", "heading"));

    auto* steps = new QHBoxLayout;
    steps->setSpacing(6);
    const char* step_names[] = {"密碼", "授權", "AI 驗證"};
    for (int i = 0; i < 3; i++) {
        steps_[i] = makeLabel(step_names[i], "step");
        steps_[i]->setAlignment(Qt::AlignCenter);
        steps->addWidget(steps_[i], 1);
    }
    box->addLayout(steps);

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    buttons->addWidget(door_button_ = new QPushButton("開門"), 1);
    buttons->addWidget(lock_button_ = new QPushButton("上鎖"), 1);
    buttons->addWidget(alarm_button_ = new QPushButton("啟動警報"), 1);
    box->addLayout(buttons);

    // 按鈕文字由 refresh 依狀態決定，按下時做的就是文字寫的那件事
    connect(door_button_, &QPushButton::clicked,
            [this] { setDoor(home_, hw_, door_button_->text() == "開門"); });
    connect(lock_button_, &QPushButton::clicked, [this] { lockVault(home_, hw_); });
    connect(alarm_button_, &QPushButton::clicked,
            [this] { setAlarm(home_, alarm_button_->text() == "啟動警報"); });
    return card;
}

// 三個分頁：鏡頭、黑盒子紀錄、設定
QWidget* MainWindow::makeTabs() {
    const HomeData defaults;
    tabs_ = new QTabWidget;

    // 鏡頭
    auto* camera_page = new QWidget;
    auto* camera_box = new QVBoxLayout(camera_page);
    camera_box->setContentsMargins(16, 16, 16, 16);
    camera_box->setSpacing(10);
    camera_box->addWidget(video_ = makeLabel("", "video"), 1);
    video_->setAlignment(Qt::AlignCenter);
    video_->setMinimumSize(320, 200);
    auto* camera_row = new QHBoxLayout;
    camera_row->addWidget(ai_text_ = makeLabel("", "note"), 1);
    camera_row->addWidget(camera_box_ = new QCheckBox("開啟鏡頭"));
    camera_box->addLayout(camera_row);
    connect(camera_box_, &QCheckBox::clicked, [this](bool on) {
        std::lock_guard<std::mutex> guard(home_.lock);
        home_.camera_on = on;
    });
    tabs_->addTab(camera_page, "鏡頭");

    // 黑盒子紀錄
    auto* log_page = new QWidget;
    auto* log_box = new QVBoxLayout(log_page);
    log_box->setContentsMargins(16, 16, 16, 16);
    log_table_ = new QTableWidget(0, 4);
    log_table_->setHorizontalHeaderLabels({"時間", "操作", "密碼", "結果"});
    log_table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    log_table_->horizontalHeader()->setStretchLastSection(true);
    log_table_->verticalHeader()->hide();
    log_table_->setShowGrid(false);
    log_table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    log_box->addWidget(log_table_, 1);
    auto* clear_button = new QPushButton("清除紀錄");
    log_box->addWidget(clear_button);
    connect(clear_button, &QPushButton::clicked, [this] { hw_.clearLog(); });
    tabs_->addTab(log_page, "紀錄");

    // 設定：每個欄位一改就生效
    auto* setting_page = new QWidget;
    auto* form = new QGridLayout(setting_page);
    form->setContentsMargins(20, 18, 20, 18);
    form->setVerticalSpacing(12);
    form->setHorizontalSpacing(14);
    form->setColumnStretch(1, 1);
    form->setRowStretch(5, 1);

    auto* threshold = new QSlider(Qt::Horizontal);
    threshold->setRange(0, 1023);
    threshold->setValue(defaults.light_threshold);
    threshold_text_ = makeLabel(QString("天黑門檻 %1").arg(defaults.light_threshold), "");
    form->addWidget(threshold_text_, 0, 0);
    form->addWidget(threshold, 0, 1);
    connect(threshold, &QSlider::valueChanged, [this](int value) {
        std::lock_guard<std::mutex> guard(home_.lock);
        home_.light_threshold = value;
        threshold_text_->setText(QString("天黑門檻 %1").arg(value));
    });

    auto* dark_high = new QCheckBox("越暗數值越高");
    dark_high->setChecked(defaults.dark_high);
    form->addWidget(dark_high, 1, 1);
    connect(dark_high, &QCheckBox::clicked, [this](bool on) {
        std::lock_guard<std::mutex> guard(home_.lock);
        home_.dark_high = on;
    });

    auto* auto_camera = new QCheckBox("天黑自動開啟鏡頭");
    auto_camera->setChecked(defaults.auto_camera);
    form->addWidget(auto_camera, 2, 1);
    connect(auto_camera, &QCheckBox::clicked, [this](bool on) {
        std::lock_guard<std::mutex> guard(home_.lock);
        home_.auto_camera = on;
    });

    auto* badge = new QComboBox;
    badge->addItems({"藍色", "綠色", "黃色", "紅色"}); // 順序與 BadgeColor 相同
    form->addWidget(new QLabel("識別證顏色"), 3, 0);
    form->addWidget(badge, 3, 1);
    connect(badge, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), [this](int index) {
        std::lock_guard<std::mutex> guard(home_.lock);
        home_.badge_color = BadgeColor(index);
    });

    auto* server = new QLineEdit(QString::fromStdString(defaults.server));
    form->addWidget(new QLabel("伺服器 IP"), 4, 0);
    form->addWidget(server, 4, 1);
    connect(server, &QLineEdit::editingFinished, [this, server] {
        std::lock_guard<std::mutex> guard(home_.lock);
        home_.server = server->text().trimmed().toStdString();
    });
    tabs_->addTab(setting_page, "設定");
    return tabs_;
}

// 跳出密碼鍵盤（觸控或鍵盤都能輸入），送出第一重驗證
void MainWindow::askPassword() {
    QDialog dialog(this);
    dialog.setWindowTitle("保險室解鎖");
    auto* grid = new QGridLayout(&dialog);
    grid->setContentsMargins(24, 22, 24, 24);
    grid->setSpacing(10);
    grid->addWidget(makeLabel("輸入保險室密碼", "heading"), 0, 0, 1, 3);
    grid->addWidget(makeLabel("密碼正確後，還要在手機上授權", "note"), 1, 0, 1, 3);

    auto* input = new QLineEdit;
    input->setObjectName("password");
    input->setEchoMode(QLineEdit::Password);
    input->setAlignment(Qt::AlignCenter);
    input->setMaxLength(31);
    grid->addWidget(input, 2, 0, 1, 3);
    connect(input, &QLineEdit::returnPressed, &dialog, &QDialog::accept);

    const QStringList keys = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "清除", "0", "確定"};
    for (int i = 0; i < keys.size(); i++) {
        auto* key = new QPushButton(keys[i]);
        key->setObjectName(keys[i] == "確定" ? "primary" : "key");
        key->setAutoDefault(false);
        grid->addWidget(key, 3 + i / 3, i % 3);
        connect(key, &QPushButton::clicked, [&dialog, input, keys, i] {
            if (keys[i] == "清除") input->clear();
            else if (keys[i] == "確定") dialog.accept();
            else input->insert(keys[i]);
        });
    }
    input->setFocus();

    if (dialog.exec() == QDialog::Accepted && !input->text().isEmpty()) {
        submitPassword(home_, hw_, input->text().toStdString());
    }
}

// 天黑時整個畫面換成深色，天亮再換回來
void MainWindow::applyTheme(bool night) {
    QString style = STYLE;
    style.replace("@bg", night ? "#12172B" : "#E6EBF2");
    style.replace("@card", night ? "#1D2442" : "#FFFFFF");
    style.replace("@field", night ? "#2A3258" : "#EEF1F6");
    style.replace("@line", night ? "#3A4474" : "#D5DCE8");
    style.replace("@ink", night ? "#EEF1F8" : "#1B2340");
    style.replace("@sub", night ? "#A6B0D0" : "#59627F");
    style.replace("@off", night ? "#66709A" : "#A3ABBF");
    setStyleSheet(style);
    night_theme_ = night;
}

// 每 0.1 秒執行一次：複製一份目前狀態，再更新所有畫面
void MainWindow::refresh() {
    HomeData now;
    {
        std::lock_guard<std::mutex> guard(home_.lock);
        now = home_;
    }
    bool waiting = now.vault == VaultState::WAITING;
    bool unlocked = now.vault == VaultState::UNLOCKED;
    bool lamps = now.mode == HomeMode::THEATER || (now.night && now.mode != HomeMode::AWAY);

    if (now.night != night_theme_) applyTheme(now.night);
    house_->setScene(QString::fromStdString(now.message), now.night, lamps, now.door_open, now.alarm);
    for (int i = 0; i < 3; i++) mode_buttons_[i]->setChecked(int(now.mode) == i);
    unlock_button_->setEnabled(!unlocked);

    setLook(driver_pill_, hw_.homeReady() ? "on" : "");
    setLook(light_pill_, now.light >= 0 ? "on" : "");
    setLook(server_pill_, now.server_ok ? "on" : "");
    setLook(camera_pill_, now.ai.camera_ok ? "on" : "");

    // 感測器，讀不到就顯示 --
    light_value_->setText(now.light < 0 ? "--" : QString::number(now.light));
    light_note_->setText(now.light < 0 ? "沒有讀到" : now.night ? "天黑了" : "白天");

    // 和實體 LED 同步的四個燈號，暗的用灰色
    const char* led_names[] = {"系統&nbsp;&nbsp;&nbsp;", "照明<br>", "解鎖&nbsp;&nbsp;&nbsp;", "警報"};
    const char* led_colors[] = {"#2FA66A", "#F5A524", "#3B6FE0", "#E0483E"};
    QString leds;
    for (int i = 0; i < 4; i++) {
        bool on = (now.leds >> i) & 1;
        leds += QString("<font color='%1'>●</font> %2").arg(on ? led_colors[i] : "#A3ABBF").arg(led_names[i]);
    }
    leds_->setText(leds);

    // 保險室
    vault_title_->setText(unlocked ? (now.door_open ? "保險室已開門" : "保險室已解鎖")
                          : waiting ? "保險室驗證中" : "保險室已上鎖");
    setLook(steps_[0], waiting || unlocked ? "done" : "");
    setLook(steps_[1], unlocked || (waiting && now.phone_ok) ? "done" : waiting ? "now" : "");
    setLook(steps_[2], unlocked ? "done" : waiting && now.phone_ok ? "now" : "");
    door_button_->setText(now.door_open ? "關門" : "開門");
    door_button_->setEnabled(unlocked);
    lock_button_->setText(waiting ? "取消驗證" : "上鎖");
    lock_button_->setEnabled(waiting || unlocked);
    alarm_button_->setText(now.alarm ? "解除警報" : "啟動警報");
    setLook(alarm_button_, now.alarm ? "alarm" : "");

    // 目前打開的分頁
    camera_box_->setChecked(now.camera_on);
    if (tabs_->currentIndex() == 0) {
        std::string problem = aiProblem(now.ai, nowMs());
        ai_text_->setText(!now.camera_on ? "鏡頭未開啟"
                          : problem.empty() ? QString("AI 驗證可通過　%1 FPS").arg(now.fps, 0, 'f', 0)
                                            : QString::fromStdString(problem));
        if (now.frame.empty()) {
            video_->setText(now.camera_on ? "正在連接鏡頭…" : "鏡頭未開啟");
        } else {
            // 只限制遠端預覽的傳輸量。相機取樣、YOLO 及驗證仍使用原始影格。
            static const bool remote = qEnvironmentVariableIsSet("SMART_HOME_VNC");
            static long long next_preview = 0;
            if (remote && nowMs() < next_preview) return;
            next_preview = nowMs() + 300;
            QImage image(now.frame.data, now.frame.cols, now.frame.rows, int(now.frame.step), QImage::Format_RGB888);
            if (remote) {
                const auto preview = image.scaled(208, 156, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                                        .rgbSwapped().convertToFormat(QImage::Format_RGB16);
                video_->setPixmap(QPixmap::fromImage(preview).scaled(video_->size(), Qt::KeepAspectRatio,
                                                                     Qt::FastTransformation));
                return;
            }
            video_->setPixmap(QPixmap::fromImage(image.rgbSwapped())
                                  .scaled(video_->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
        }
    } else if (tabs_->currentIndex() == 1) {
        refreshLog();
    }
}

// 從驅動程式讀出黑盒子並填進表格，最新的在最上面，失敗的用紅字
void MainWindow::refreshLog() {
    QString text = QString::fromStdString(hw_.readLog());
    if (text == last_log_) return;
    last_log_ = text;

    QStringList lines = text.split('\n', QString::SkipEmptyParts);
    log_table_->setRowCount(lines.size());
    for (int row = 0; row < lines.size(); row++) {
        QStringList part = lines[lines.size() - 1 - row].split(" | ");
        if (part.size() < 4) continue;
        QString password = QStringList(part.mid(2, part.size() - 3)).join(" | "); // 密碼裡也可能有 |
        QString result = part.last();
        const QString cells[] = {part[0].mid(5), part[1], password, result};
        bool failed = result.contains("WRONG") || result.contains("NO_") || result.contains("NOT_") ||
                      result.contains("DENIED") || result.contains("FAILED");
        for (int column = 0; column < 4; column++) {
            auto* item = new QTableWidgetItem(cells[column]);
            if (failed) item->setForeground(QColor("#E0483E"));
            log_table_->setItem(row, column, item);
        }
    }
}
