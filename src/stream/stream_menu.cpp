#include "stream_controller.h"
#include "common/bridge_record.h"
#include <QLocale>
#include <QTime>

void StreamController::setQuickMenu(bool enabled)
{
    if (enabled == quickMenu_)
        return;
    quickMenu_ = enabled;
    emit changed();
}

void StreamController::applyMenuAction(const menu::Action& action)
{
    switch (action.id)
    {
    case menu::Id::Brightness:
        stepGamepadBrightness(action.step);
        break;
    case menu::Id::Volume:
        setAudioGain(menu::stepVolume(audioGain_, action.step));
        emit audioGainAdjusted(audioGain_);
        break;
    case menu::Id::Rumble:
        setRumbleEnabled(!rumbleEnabled());
        break;
    case menu::Id::Mute:
        setAudioEnabled(!audioEnabled_);
        emit audioEnabledAdjusted(audioEnabled_);
        break;
    }
}

video::MenuView StreamController::menuView() const
{
    const auto& quick = input_.quickMenu();
    video::MenuView view;
    view.title = tr("Quick menu");
    view.clock = QLocale::system().toString(QTime::currentTime(), QLocale::ShortFormat);
    view.battery = input_.batteryLevel();
    view.charging = input_.charging();
    view.selected = quick.selected();
    for (const auto id : quick.items())
    {
        video::MenuTile tile;
        switch (id)
        {
        case menu::Id::Brightness:
            tile = {tr("Brightness"), video::Icon::Brightness, gamepadBrightness_,
                    int(GAMEPAD_BRIGHTNESS_MAX)};
            break;
        case menu::Id::Volume:
            tile = {tr("Volume"), video::Icon::Volume, menu::volumeLevel(audioGain_),
                    menu::VolumeLevels};
            break;
        case menu::Id::Rumble:
            tile.label = tr("Rumble");
            tile.icon = video::Icon::Rumble;
            tile.on = rumbleEnabled();
            break;
        case menu::Id::Mute:
            tile.label = tr("Mute");
            tile.icon = video::Icon::Mute;
            tile.on = !audioEnabled_;
            break;
        }
        view.tiles.append(tile);
    }
    view.hints = {{video::Button::LeftRight, tr("Select")}};
    if (menu::isToggle(quick.items()[quick.selected()]))
        view.hints.append({video::Button::A, tr("Switch")});
    else
        view.hints.append({video::Button::UpDown, tr("Adjust")});
    view.hints.append({video::Button::B, tr("Close")});
    return view;
}

void StreamController::updateMenu()
{
    input_.setQuickMenuAvailable(quickMenu_ && linkLive());
    if (!input_.quickMenu().open())
    {
        if (menuView_)
            capture_.preparer().setMenu(menuView_ = nullptr);
        return;
    }
    auto view = menuView();
    if (menuView_ && *menuView_ == view)
        return;
    menuView_ = std::make_shared<const video::MenuView>(std::move(view));
    capture_.preparer().setMenu(menuView_);
}
