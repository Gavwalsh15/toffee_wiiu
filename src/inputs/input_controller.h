#pragma once
#include <QObject>
#include <QRect>
#include <QVariantList>
#include <QElapsedTimer>
#include <QTimer>
#include "gamepad_buttons.h"
#include "quick_menu.h"
#include "virtual_controller.h"
class InputController : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool active READ active NOTIFY changed)
    Q_PROPERTY(quint32 buttons READ buttons NOTIFY changed)
    Q_PROPERTY(QVariantList controls READ controls CONSTANT)
    Q_PROPERTY(QVariantList axes READ axes NOTIFY changed)
    Q_PROPERTY(QVariantList rawAxes READ rawAxes NOTIFY changed)
    Q_PROPERTY(QVariantList accel READ accel NOTIFY changed)
    Q_PROPERTY(QVariantList gyro READ gyro NOTIFY changed)
    Q_PROPERTY(bool touchActive READ touchActive NOTIFY changed)
    Q_PROPERTY(int touchX READ touchX NOTIFY changed)
    Q_PROPERTY(int touchY READ touchY NOTIFY changed)
    Q_PROPERTY(bool touchAsMouse READ touchAsMouse WRITE setTouchAsMouse NOTIFY changed)
    Q_PROPERTY(bool realTouch READ realTouch WRITE setRealTouch NOTIFY changed)
    Q_PROPERTY(QRect touchArea READ touchArea WRITE setTouchArea NOTIFY changed)
    Q_PROPERTY(int batteryLevel READ batteryLevel NOTIFY changed)
    Q_PROPERTY(bool pluggedIn READ pluggedIn NOTIFY changed)
    Q_PROPERTY(bool charging READ charging NOTIFY changed)
    Q_PROPERTY(bool headphones READ headphones NOTIFY changed)
    Q_PROPERTY(bool powerButton READ powerButton NOTIFY changed)
    Q_PROPERTY(int volume READ volume NOTIFY changed)
    Q_PROPERTY(quint64 reports READ reports NOTIFY changed)
    Q_PROPERTY(double deadZone READ deadZone WRITE setDeadZone NOTIFY changed)
    Q_PROPERTY(bool virtualPad READ virtualPad WRITE setVirtualPad NOTIFY changed)
    Q_PROPERTY(bool xboxLayout READ xboxLayout WRITE setXboxLayout NOTIFY changed)
    Q_PROPERTY(QString virtualPadStatus READ virtualPadStatus NOTIFY changed)
    Q_PROPERTY(bool virtualPadDriverMissing READ virtualPadDriverMissing NOTIFY changed)
  public:
    explicit InputController(QObject* parent = nullptr);
    ~InputController() override;
    bool active() const { return active_; }
    quint32 buttons() const { return buttons_; }
    QVariantList axes() const;
    QVariantList rawAxes() const;
    QVariantList controls() const;
    // What games get: the same as above, but nothing while the quick menu is open.
    quint32 gameButtons() const { return gameButtons_; }
    QVariantList gameAxes() const;
    QVariantList gameRawAxes() const;
    bool gameTouchActive() const { return touchActive_ && !touchBlocked_; }
    const menu::QuickMenu& quickMenu() const { return quickMenu_; }
    void setQuickMenuItems(std::vector<menu::Id> items) { quickMenu_.setItems(std::move(items)); }
    // The menu opens only while there is a picture to show it on.
    void setQuickMenuAvailable(bool value) { quickMenu_.setEnabled(value); }
    QVariantList accel() const
    {
        using gamepad::AccelPerG;
        return {accel_[0] / AccelPerG, accel_[1] / AccelPerG, accel_[2] / AccelPerG};
    }
    QVariantList gyro() const
    {
        using gamepad::GyroDegreesPerCount;
        return {gyro_[0] * GyroDegreesPerCount, gyro_[1] * GyroDegreesPerCount,
                gyro_[2] * GyroDegreesPerCount};
    }
    QVariantList gameGyro() const { return menuCaptured_ ? QVariantList{0.0, 0.0, 0.0} : gyro(); }
    bool touchActive() const { return touchActive_; }
    int touchX() const { return touchX_; }
    int touchY() const { return touchY_; }
    // 1 (nearly empty) to 6 (full), or 0 if unknown: the GamePad gives no level while it charges.
    int batteryLevel() const { return batteryLevel_; }
    // The report's battery byte as it is. Its scale is not documented.
    int batteryRaw() const { return batteryRaw_; }
    bool pluggedIn() const { return power_ & gamepad::PowerPluggedIn; }
    bool charging() const { return power_ & gamepad::PowerCharging; }
    bool headphones() const { return power_ & gamepad::PowerHeadphones; }
    bool powerButton() const { return powerButton_; }
    // The volume slider, 0 to 255.
    int volume() const { return volume_; }
    bool touchAsMouse() const { return touchAsMouse_; }
    quint64 reports() const { return reports_; }
    double deadZone() const { return deadZone_; }
    void setDeadZone(double value);
    void setTouchAsMouse(bool value);
    bool realTouch() const { return realTouch_; }
    void setRealTouch(bool value);
    QRect touchArea() const { return touchArea_; }
    void setTouchArea(const QRect& value);
    bool virtualPad() const { return virtualPad_.enabled(); }
    void setVirtualPad(bool value) { virtualPad_.setEnabled(value); }
    bool xboxLayout() const { return virtualPad_.xboxLayout(); }
    void setXboxLayout(bool value) { virtualPad_.setXboxLayout(value); }
    QString virtualPadStatus() const { return virtualPad_.status(); }
    bool virtualPadDriverMissing() const
    {
        return virtualPad_.state() == VirtualController::State::DriverMissing;
    }
    Q_INVOKABLE void retryVirtualPad() { virtualPad_.retry(); }
    Q_INVOKABLE void installVirtualPadDriver() { virtualPad_.installDriver(); }
    bool report(quint32 sequence, const QByteArray& report);
    // A report as the bridge sends it, from the decoded values (for `toffee-cli dsu --simulate`).
    static QByteArray makeReport(quint32 buttons, const quint16 (&sticks)[4]);
    // Rumbles the GamePad, 0 (off) to 255, until the next call.
    void rumble(int strength) { emit rumbleRequested(strength); }
    void bridgeLost();
    void clear();
    void reset();
  signals:
    void changed();
    void powerButtonChanged(bool pressed);
    void rumbleRequested(int strength);
    void brightnessStepRequested(int step);
    void menuActionRequested(const menu::Action& action);

  private:
    void expire();
    void updatePower(const QByteArray& report);
    void setPowerButton(bool pressed);
    void updateMouse(bool touchActive);
    void updateQuickMenu();
    bool active_ = false, haveSequence_ = false;
    bool touchActive_ = false;
    bool touchAsMouse_ = false, mouseButtonDown_ = false;
    bool realTouch_ = true, pressedAsTouch_ = false;
    QRect touchArea_;
    int lastX_ = 0, lastY_ = 0;
    quint32 buttons_ = 0, sequence_ = 0;
    quint16 raw_[4] = {gamepad::StickCentre, gamepad::StickCentre, gamepad::StickCentre,
                       gamepad::StickCentre};
    int touchX_ = 0, touchY_ = 0;
    int accel_[3] = {0, 0, 0}, gyro_[3] = {0, 0, 0};
    quint8 power_ = 0, batteryRaw_ = 0, volume_ = 0;
    int batteryLevel_ = 0;
    bool powerButton_ = false;
    bool powerButtonSeenUp_ = false; // it can still be held from switching the GamePad on
    quint64 reports_ = 0;
    double deadZone_ = 0.1;
    menu::QuickMenu quickMenu_;
    quint32 gameButtons_ = 0;
    bool menuCaptured_ = false;
    bool touchBlocked_ = false; // until a touch that began in the menu ends
    QElapsedTimer menuClock_;
    QElapsedTimer lastReport_;
    QTimer expiry_;
    VirtualController virtualPad_;
};
