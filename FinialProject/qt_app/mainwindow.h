// mainwindow.h - 中控台主畫面
#pragma once

#include <QCheckBox>
#include <QLabel>
#include <QMainWindow>
#include <QPushButton>
#include <QTableWidget>
#include <QTabWidget>

#include "hardware.h"
#include "home_state.h"
#include "house_view.h"

class MainWindow : public QMainWindow {
public:
    MainWindow(HomeState& home, Hardware& hw);

private:
    QWidget* makeVaultCard();
    QWidget* makeTabs();
    void askPassword();
    void applyTheme(bool night);
    void refresh();
    void refreshLog();

    HomeState& home_;
    Hardware& hw_;
    bool night_theme_ = false;
    QString last_log_;

    HouseView* house_;
    QLabel *driver_pill_, *light_pill_, *server_pill_, *camera_pill_;
    QPushButton *mode_buttons_[3], *unlock_button_;
    QLabel *light_value_, *light_note_, *humidity_value_, *humidity_note_;
    QLabel *temperature_value_, *temperature_note_, *leds_;
    QLabel *vault_title_, *steps_[3];
    QPushButton *door_button_, *lock_button_, *alarm_button_;
    QTabWidget* tabs_;
    QLabel *video_, *ai_text_, *threshold_text_;
    QCheckBox* camera_box_;
    QTableWidget* log_table_;
};
