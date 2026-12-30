#include "house_view.h"

#include <QPainter>
#include <QPainterPath>
#include <QTimer>
#include <algorithm>
#include <cmath>

// 混合兩個顏色，t 為 0 是 a、1 是 b
static QColor mix(const QColor& a, const QColor& b, double t) {
    return QColor(a.red() + (b.red() - a.red()) * t, a.green() + (b.green() - a.green()) * t,
                  a.blue() + (b.blue() - a.blue()) * t);
}

// 畫一圈往外變淡的光暈
static void drawGlow(QPainter& p, QPointF center, double radius, QColor color, double strength) {
    QRadialGradient glow(center, radius);
    color.setAlphaF(strength);
    glow.setColorAt(0, color);
    color.setAlphaF(0);
    glow.setColorAt(1, color);
    p.setBrush(glow);
    p.drawEllipse(center, radius, radius);
}

// 每 40 毫秒把天色、燈光和門往目標移動一點，有變化才重畫
HouseView::HouseView() {
    setMinimumSize(480, 260);
    auto* timer = new QTimer(this);
    connect(timer, &QTimer::timeout, [this] {
        bool changed = alarm_;
        auto move = [&changed](double& value, bool on, double step) {
            double next = on ? std::min(1.0, value + step) : std::max(0.0, value - step);
            changed = changed || next != value;
            value = next;
        };
        move(night_, night_on_, 0.04);
        move(lamps_, lamps_on_, 0.08);
        move(door_, door_on_, 0.04); // 約 1 秒，和伺服馬達同步
        tick_++;
        if (changed) update();
    });
    timer->start(40);
}

// 設定房子要變成的樣子
void HouseView::setScene(const QString& message, bool night, bool lamps, bool door_open, bool alarm) {
    // 遠端展示省去整片天空的連續重繪，讓燈號和按鍵即時更新。
    static const bool remote = qEnvironmentVariableIsSet("SMART_HOME_VNC");
    if (remote && (night_on_ != night || lamps_on_ != lamps || door_on_ != door_open)) {
        night_ = night;
        lamps_ = lamps;
        door_ = door_open;
        update();
    }
    if (message != message_ || alarm != alarm_) update();
    message_ = message;
    night_on_ = night;
    lamps_on_ = lamps;
    door_on_ = door_open;
    alarm_ = alarm;
}

// 由後往前畫：天空、山、地面、房子、門、警報燈、文字
void HouseView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);

    QPainterPath corners;
    corners.addRoundedRect(QRectF(0, 0, width(), height()), 20, 20);
    p.setClipPath(corners);

    // 縮放到剛好看得到整棟房子（寬 620、高 300），中心在 x = 480，底部在 y = 345
    p.save();
    double scale = std::min(width() / 620.0, height() / 300.0);
    p.translate(width() / 2.0 - 480 * scale, height() - 345 * scale);
    p.scale(scale, scale);

    // 天空
    QLinearGradient sky(0, 0, 0, 285);
    sky.setColorAt(0, mix("#A9CBE8", "#0F1533", night_));
    sky.setColorAt(0.6, mix("#D6E4EE", "#2C3166", night_));
    sky.setColorAt(1, mix("#FBE8CF", "#7A5078", night_));
    p.setBrush(sky);
    p.drawRect(QRectF(-1000, -1000, 3000, 1300));

    // 星星、太陽下山、月亮升起
    const double stars[][3] = {{190, 40, 1.4}, {225, 128, 1.0}, {262, 78, 1.6}, {318, 20, 1.0}, {300, 120, 1.2},
                               {420, 34, 1.3}, {505, 12, 1.0}, {575, 66, 1.5}, {628, 26, 1.1}, {612, 142, 1.0},
                               {770, 30, 1.4}, {785, 140, 1.0}, {60, 90, 1.2}, {900, 80, 1.2}};
    p.setBrush(QColor("#FFFFFF"));
    p.setOpacity(night_ * 0.9);
    for (const auto& s : stars) p.drawEllipse(QPointF(s[0], s[1]), s[2], s[2]);
    p.setOpacity(1);
    p.setBrush(QColor("#FFD27A"));
    p.drawEllipse(QPointF(715, 92 + 230 * night_), 27, 27);
    QPointF moon(715, 300 - 215 * night_);
    drawGlow(p, moon, 80, "#DDE4FF", 0.35 * night_);
    p.setBrush(QColor("#F2F1E4"));
    p.drawEllipse(moon, 22, 22);

    // 遠山與地面
    QPainterPath hills;
    hills.moveTo(-1000, 290);
    hills.lineTo(-1000, 232);
    hills.lineTo(0, 232);
    hills.cubicTo(120, 170, 210, 215, 320, 222);
    hills.cubicTo(470, 232, 560, 175, 690, 200);
    hills.cubicTo(770, 214, 810, 196, 860, 186);
    hills.lineTo(2000, 186);
    hills.lineTo(2000, 290);
    p.setBrush(mix("#B4CAD2", "#262C5A", night_));
    p.drawPath(hills);
    p.setBrush(mix("#93B49A", "#182042", night_));
    p.drawRect(QRectF(-1000, 285, 3000, 70));

    // 樹
    const double trees[][3] = {{232, 212, 1.0}, {186, 236, 0.7}, {770, 214, 1.05}};
    for (const auto& t : trees) {
        p.setBrush(mix("#7A6A5C", "#141A38", night_));
        p.drawRect(QRectF(t[0] - 3 * t[2], t[1], 6 * t[2], 290 - t[1]));
        p.setBrush(mix("#6E9C80", "#1E2850", night_));
        p.drawEllipse(QPointF(t[0], t[1]), 30 * t[2], 44 * t[2]);
    }

    // 房子：牆面、側翼與深色屋簷
    QColor wall = mix("#FCFAF5", "#3B437A", night_);
    QColor side = mix("#E9E3D8", "#2F376A", night_);
    QColor roof = mix("#2A3358", "#0E1430", night_);
    p.setBrush(side);
    p.drawRect(QRectF(590, 196, 118, 90));
    p.setBrush(wall);
    p.drawRect(QRectF(300, 160, 290, 126));
    p.drawRect(QRectF(352, 92, 176, 66));
    p.setBrush(roof);
    p.drawRect(QRectF(584, 189, 134, 8));
    p.drawRect(QRectF(286, 152, 316, 9));
    p.drawRect(QRectF(340, 84, 200, 9));

    // 窗戶：白天是玻璃，開燈後透出琥珀色燈光
    QColor glass = mix(mix("#A8C6D8", "#1B2350", night_), "#FFCB66", lamps_);
    drawGlow(p, QPointF(385, 215), 150, "#FFB43C", 0.45 * lamps_ * night_);
    drawGlow(p, QPointF(440, 124), 110, "#FFB43C", 0.35 * lamps_ * night_);
    p.setBrush(glass);
    p.drawRect(QRectF(324, 188, 122, 62));
    p.drawRect(QRectF(372, 108, 56, 34));
    p.drawRect(QRectF(452, 108, 56, 34));
    p.drawRect(QRectF(614, 218, 70, 26));
    p.setBrush(roof);
    p.drawRect(QRectF(383, 188, 3, 62));
    p.drawRect(QRectF(324, 210, 122, 2));

    // 門：打開時露出室內燈光，並照亮門前的地面
    QColor light("#FFC45A");
    light.setAlphaF(0.55 * door_);
    p.setBrush(light);
    p.drawPolygon(QPolygonF() << QPointF(490, 286) << QPointF(546, 286) << QPointF(600, 345) << QPointF(430, 345));
    p.setBrush(QColor("#FFDD94"));
    p.drawRect(QRectF(490, 196, 56, 90));
    double edge = 546 - 50 * door_;
    p.setBrush(mix("#C9772B", "#8F4F22", night_));
    p.drawPolygon(QPolygonF() << QPointF(490, 196) << QPointF(edge, 196 - 7 * door_)
                              << QPointF(edge, 286 + 9 * door_) << QPointF(490, 286));
    p.setBrush(QColor("#FFE9C4"));
    p.drawEllipse(QPointF(edge - 8 + 5 * door_, 243), 2.6, 2.6);

    // 警報燈：平常是暗紅色，警報時閃爍並把天空染紅
    double flash = alarm_ ? 0.5 + 0.5 * std::sin(tick_ * 0.5) : 0;
    drawGlow(p, QPointF(440, 78), 330, "#FF3B30", 0.55 * flash);
    p.setBrush(mix("#A8453F", "#FF5A4D", flash));
    p.drawRoundedRect(QRectF(432, 71, 16, 13), 5, 5);
    p.restore();

    // 目前狀況
    QFont font = p.font();
    font.setPixelSize(27);
    font.setBold(true);
    p.setFont(font);
    p.setPen(mix("#1B2340", "#FFFFFF", night_));
    p.drawText(QRectF(26, 20, width() - 52, 80), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, message_);
}
