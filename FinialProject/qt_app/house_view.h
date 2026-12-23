// house_view.h - 主畫面上會跟著感測器變化的房子
#pragma once

#include <QWidget>

class HouseView : public QWidget {
public:
    HouseView();
    void setScene(const QString& message, bool night, bool lamps, bool door_open, bool alarm);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString message_;
    bool night_on_ = false, lamps_on_ = false, door_on_ = false, alarm_ = false;
    double night_ = 0, lamps_ = 0, door_ = 0; // 動畫目前的進度，0~1
    int tick_ = 0;
};
