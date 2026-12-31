#include "quick_menu.h"
#include "gamepad_buttons.h"
#include <QStringList>
#include <algorithm>
#include <cmath>

namespace menu {
namespace {
struct Named {
    Id id;
    const char* name;
};
constexpr Named Names[] = {{Id::Brightness, "brightness"},
                           {Id::Volume, "volume"},
                           {Id::Rumble, "rumble"},
                           {Id::Mute, "mute"}};
constexpr double VolumeGains[VolumeLevels] = {0.5, 1, 2, 3, 4};
constexpr double GainEpsilon = 0.01;
} // namespace

bool isToggle(Id id) { return id == Id::Rumble || id == Id::Mute; }

const char* name(Id id)
{
    for (const auto& entry : Names)
        if (entry.id == id)
            return entry.name;
    return "";
}

std::vector<Id> defaultItems() { return {Id::Brightness, Id::Volume, Id::Rumble, Id::Mute}; }

bool parseItems(const QString& text, bool& enabled, std::vector<Id>& items, QString& error)
{
    const QString trimmed = text.trimmed().toLower();
    if (trimmed == "off" || trimmed == "false" || trimmed == "none")
    {
        enabled = false;
        return true;
    }
    std::vector<Id> parsed;
    for (const QString& part : trimmed.split(',', Qt::SkipEmptyParts))
    {
        const QString word = part.trimmed();
        const auto* match = std::find_if(std::begin(Names), std::end(Names),
                                         [&](const Named& n) { return word == n.name; });
        if (match == std::end(Names))
        {
            error =
                QString("\"%1\" is not a menu item (brightness, volume, rumble, mute)").arg(word);
            return false;
        }
        if (std::find(parsed.begin(), parsed.end(), match->id) != parsed.end())
        {
            error = QString("\"%1\" is listed twice").arg(word);
            return false;
        }
        parsed.push_back(match->id);
    }
    if (parsed.empty())
    {
        error = "The menu needs at least one item, or \"off\"";
        return false;
    }
    enabled = true;
    items = std::move(parsed);
    return true;
}

int volumeLevel(double gain)
{
    const auto above =
        std::upper_bound(std::begin(VolumeGains), std::end(VolumeGains), gain + GainEpsilon);
    return std::max(1, int(above - std::begin(VolumeGains)));
}

double stepVolume(double gain, int step)
{
    if (step > 0)
    {
        const auto next =
            std::upper_bound(std::begin(VolumeGains), std::end(VolumeGains), gain + GainEpsilon);
        return next == std::end(VolumeGains) ? VolumeGains[VolumeLevels - 1] : *next;
    }
    const auto same =
        std::lower_bound(std::begin(VolumeGains), std::end(VolumeGains), gain - GainEpsilon);
    return same == std::begin(VolumeGains) ? VolumeGains[0] : *(same - 1);
}

void QuickMenu::setEnabled(bool enabled)
{
    if (enabled == enabled_)
        return;
    enabled_ = enabled;
    if (open_)
        closeMenu(previous_);
    homeDown_ = comboUsed_ = waitHomeUp_ = false;
}

void QuickMenu::setItems(std::vector<Id> items)
{
    if (items.empty())
        return;
    items_ = std::move(items);
    selected_ = 0;
}

void QuickMenu::reset()
{
    open_ = homeDown_ = comboUsed_ = waitHomeUp_ = false;
    previous_ = suppressed_ = stickDirection_ = 0;
    pulseUntil_ = 0;
}

void QuickMenu::openMenu(qint64 nowMs)
{
    open_ = true;
    waitHomeUp_ = true;
    comboUsed_ = true;
    selected_ = 0;
    lastActivity_ = nowMs;
}

void QuickMenu::closeMenu(quint32 buttons)
{
    open_ = false;
    suppressed_ = buttons;
}

quint32 QuickMenu::stickPressed(Stick stick)
{
    using namespace gamepad;
    const double x = std::abs(stick.x), y = std::abs(stick.y);
    if (std::max(x, y) < StickRelease)
        stickDirection_ = 0;
    if (stickDirection_ || std::max(x, y) < StickPress)
        return 0;
    stickDirection_ = x >= y ? (stick.x > 0 ? Right : Left) : (stick.y > 0 ? Up : Down);
    return stickDirection_;
}

QuickMenu::Output QuickMenu::update(quint32 buttons, Stick stick, qint64 nowMs,
                                    std::vector<Action>& actions)
{
    using namespace gamepad;
    const quint32 pressed = buttons & ~previous_;
    const quint32 moved = pressed | stickPressed(stick);
    previous_ = buttons;
    const bool home = buttons & Home;

    suppressed_ &= buttons;
    if (!enabled_)
        return {buttons & ~suppressed_, false};

    if (!open_)
    {
        if (home)
        {
            if (!homeDown_)
            {
                homeDown_ = true;
                homeSince_ = nowMs;
                comboUsed_ = (buttons & ~Home) != 0;
                shortcutUsed_ = false;
            }
            // HOME with Plus or Minus is the GamePad's own brightness shortcut.
            if (buttons & (Plus | Minus))
                shortcutUsed_ = true;
            if (pressed & ~Home)
                comboUsed_ = true;
            if (!comboUsed_ && nowMs - homeSince_ >= OpenHoldMs)
                openMenu(nowMs);
        } else if (homeDown_)
        {
            homeDown_ = false;
            if (!shortcutUsed_ && nowMs - homeSince_ < OpenHoldMs)
                pulseUntil_ = nowMs + TapPulseMs;
        }
    } else
    {
        if (!home)
            waitHomeUp_ = false;
        const quint32 closing = waitHomeUp_ ? PadB : (PadB | Home);
        if ((pressed & closing) || nowMs - lastActivity_ >= IdleCloseMs)
            closeMenu(buttons);
        else
        {
            const int count = int(items_.size());
            const Id id = items_[selected_];
            if (moved & Left)
                selected_ = (selected_ + count - 1) % count;
            if (moved & Right)
                selected_ = (selected_ + 1) % count;
            if (!isToggle(id) && (moved & Up))
                actions.push_back({id, +1, false});
            if (!isToggle(id) && (moved & Down))
                actions.push_back({id, -1, false});
            if (isToggle(id) && (pressed & PadA))
                actions.push_back({id, 0, true});
            if (moved & (Left | Right | Up | Down | PadA))
                lastActivity_ = nowMs;
        }
    }

    Output out;
    out.captured = open_;
    out.buttons = open_ ? 0 : (buttons & ~suppressed_ & ~Home);
    if (nowMs < pulseUntil_)
        out.buttons |= Home;
    return out;
}
} // namespace menu
