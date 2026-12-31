#pragma once
#include <QString>
#include <QtGlobal>
#include <vector>

// The menu a long press of HOME opens on the GamePad's screen. This class only decides what the
// buttons mean; drawing it and changing settings happen elsewhere.
namespace menu {
enum class Id { Brightness, Volume, Rumble, Mute };

constexpr qint64 OpenHoldMs = 800;    // HOME held this long opens the menu
constexpr qint64 TapPulseMs = 120;    // how long a short HOME press reaches the game
constexpr qint64 IdleCloseMs = 10000; // the menu closes itself after this long without a button
constexpr double StickPress = 0.6, StickRelease = 0.4; // of the stick's full travel
constexpr int VolumeLevels = 5;

// One change the player asked for. A stepper moves by `step` (+1 or -1); a toggle flips.
struct Action {
    Id id;
    int step = 0;
    bool toggle = false;
};

bool isToggle(Id id);
const char* name(Id id);
std::vector<Id> defaultItems();
// "brightness, volume" or "off". Fills `enabled` and `items`; false with `error` set if bad.
bool parseItems(const QString& text, bool& enabled, std::vector<Id>& items, QString& error);

// The audio boost (0.5 to 4) as a level from 1 to VolumeLevels, and the boost one level away.
int volumeLevel(double gain);
double stepVolume(double gain, int step);

// The left stick, -1 to 1 with up and right positive.
struct Stick {
    double x = 0, y = 0;
};

class QuickMenu {
  public:
    // What the games, the virtual pad and DSU clients get for one report.
    struct Output {
        quint32 buttons = 0;
        bool captured = false; // the menu is open: no sticks, touch or buttons reach the game
    };

    bool enabled() const { return enabled_; }
    void setEnabled(bool enabled);
    const std::vector<Id>& items() const { return items_; }
    void setItems(std::vector<Id> items);
    bool open() const { return open_; }
    int selected() const { return selected_; }

    // One report, `nowMs` on any steady clock. Appends what the player changed.
    Output update(quint32 buttons, Stick stick, qint64 nowMs, std::vector<Action>& actions);
    // The GamePad went quiet or the stream ended.
    void reset();

  private:
    void openMenu(qint64 nowMs);
    void closeMenu(quint32 buttons);
    quint32 stickPressed(Stick stick);
    bool enabled_ = false, open_ = false;
    std::vector<Id> items_ = defaultItems();
    int selected_ = 0;
    quint32 previous_ = 0;
    quint32 stickDirection_ = 0; // Up, Down, Left, Right or 0
    quint32 suppressed_ = 0;     // held since the menu closed, so the game does not see them
    bool homeDown_ = false, comboUsed_ = false, shortcutUsed_ = false, waitHomeUp_ = false;
    qint64 homeSince_ = 0, pulseUntil_ = 0, lastActivity_ = 0;
};
} // namespace menu
