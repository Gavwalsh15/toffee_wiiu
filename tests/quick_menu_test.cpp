#include "check.h"
#include "inputs/gamepad_buttons.h"
#include "inputs/quick_menu.h"

namespace {
using namespace gamepad;
using menu::Id;

struct Pad {
    menu::QuickMenu quick;
    std::vector<menu::Action> actions;
    qint64 now = 0;
    menu::QuickMenu::Output last;
    menu::Stick stick;

    Pad() { quick.setEnabled(true); }
    // Holds `buttons` for `ms`, one report every 10 ms.
    void hold(quint32 buttons, qint64 ms)
    {
        for (qint64 end = now + ms; now < end; now += 10)
            last = quick.update(buttons, stick, now, actions);
    }
    void press(quint32 buttons)
    {
        hold(buttons, 30);
        hold(0, 30);
    }
    void openMenu()
    {
        hold(Home, menu::OpenHoldMs + 20);
        hold(0, 30);
    }
};

void shortTapReachesTheGameAfterRelease()
{
    Pad pad;
    pad.hold(Home, 300);
    CHECK(!(pad.last.buttons & Home));
    pad.hold(0, 10);
    CHECK(pad.last.buttons & Home);
    pad.hold(0, menu::TapPulseMs + 20);
    CHECK(!(pad.last.buttons & Home));
    CHECK(!pad.quick.open());
}

void longHoldOpensAndCaptures()
{
    Pad pad;
    pad.hold(Home, menu::OpenHoldMs - 50);
    CHECK(!pad.quick.open());
    pad.hold(Home, 100);
    CHECK(pad.quick.open());
    CHECK(pad.last.captured);
    pad.hold(Home | PadA | Up, 50);
    CHECK(pad.last.buttons == 0);
    pad.hold(0, 10);
    CHECK(pad.quick.open());
    CHECK(!(pad.last.buttons & Home)); // the long press is not a tap
}

void tapWithAnotherButtonHeldReachesTheGame()
{
    Pad pad;
    pad.hold(PadA, 100);
    pad.hold(Home | PadA, 100);
    pad.hold(PadA, 10);
    CHECK(pad.last.buttons == (Home | PadA));
}

void disablingWhileOpenKeepsHeldButtonsBack()
{
    Pad pad;
    pad.openMenu();
    pad.hold(Up, 30);
    pad.quick.setEnabled(false);
    pad.hold(Up, 30);
    CHECK(pad.last.buttons == 0);
    pad.press(Up);
    pad.hold(Up, 10);
    CHECK(pad.last.buttons == Up);
}

void comboDoesNotOpen()
{
    Pad pad;
    pad.hold(Home, 100);
    pad.hold(Home | Plus, 30);
    pad.hold(Home, menu::OpenHoldMs + 500);
    CHECK(!pad.quick.open());
    pad.hold(0, 10);
    CHECK(!(pad.last.buttons & Home));
}

void buttonHeldBeforeHomeDoesNotOpen()
{
    Pad pad;
    pad.hold(Home | PadA, menu::OpenHoldMs + 200);
    CHECK(!pad.quick.open());
}

void navigatesAndChangesValues()
{
    Pad pad;
    pad.openMenu();
    CHECK(pad.quick.selected() == 0);
    pad.press(Up);
    CHECK(pad.actions.size() == 1);
    CHECK(pad.actions[0].id == Id::Brightness && pad.actions[0].step == 1);
    pad.press(Down);
    CHECK(pad.actions.size() == 2 && pad.actions[1].step == -1);
    pad.press(Left);
    CHECK(pad.quick.selected() == 3);
    pad.press(Right);
    CHECK(pad.quick.selected() == 0);
    pad.press(Right);
    pad.press(Right);
    CHECK(pad.quick.items()[pad.quick.selected()] == Id::Rumble);
    pad.actions.clear();
    pad.press(Up);
    pad.press(PadA);
    CHECK(pad.actions.size() == 1);
    CHECK(pad.actions[0].id == Id::Rumble && pad.actions[0].toggle);
}

void stickNavigatesOnceForEachPush()
{
    Pad pad;
    pad.stick = {1, 0};
    pad.openMenu();
    CHECK(pad.quick.selected() == 0);
    pad.stick = {0, 0};
    pad.hold(0, 30);
    pad.stick = {0.9, 0.3};
    pad.hold(0, 500);
    CHECK(pad.quick.selected() == 1);
    pad.stick = {0.5, 0};
    pad.hold(0, 30);
    pad.stick = {0.9, 0};
    pad.hold(0, 30);
    CHECK(pad.quick.selected() == 1);
    pad.stick = {0, 0};
    pad.hold(0, 30);
    pad.stick = {0, -0.9};
    pad.hold(0, 30);
    CHECK(pad.actions.size() == 1);
    CHECK(pad.actions[0].id == Id::Volume && pad.actions[0].step == -1);
}

void volumeLevelsMatchTheBoost()
{
    CHECK(menu::volumeLevel(0.5) == 1);
    CHECK(menu::volumeLevel(2.0) == 3);
    CHECK(menu::volumeLevel(2.7) == 3);
    CHECK(menu::volumeLevel(4.0) == menu::VolumeLevels);
    CHECK(menu::stepVolume(2.0, 1) == 3.0);
    CHECK(menu::stepVolume(2.0, -1) == 1.0);
    CHECK(menu::stepVolume(2.7, 1) == 3.0);
    CHECK(menu::stepVolume(2.7, -1) == 2.0);
    CHECK(menu::stepVolume(4.0, 1) == 4.0);
    CHECK(menu::stepVolume(0.5, -1) == 0.5);
}

void bClosesAndDoesNotLeak()
{
    Pad pad;
    pad.openMenu();
    pad.hold(PadB, 30);
    CHECK(!pad.quick.open());
    CHECK(!(pad.last.buttons & PadB));
    pad.hold(PadB, 100);
    CHECK(!(pad.last.buttons & PadB));
    pad.hold(0, 30);
    pad.hold(PadB, 30);
    CHECK(pad.last.buttons & PadB);
}

void homeClosesOnlyAfterItWasReleased()
{
    Pad pad;
    pad.hold(Home, menu::OpenHoldMs + 100);
    CHECK(pad.quick.open());
    pad.hold(Home, 200);
    CHECK(pad.quick.open());
    pad.hold(0, 50);
    pad.hold(Home, 30);
    CHECK(!pad.quick.open());
    pad.hold(Home, menu::OpenHoldMs + 500);
    CHECK(!pad.quick.open());
}

void doesNotReopenWhileHomeStaysDown()
{
    Pad pad;
    pad.hold(Home, menu::OpenHoldMs + 100);
    pad.hold(Home | PadB, 30);
    CHECK(!pad.quick.open());
    pad.hold(Home, menu::OpenHoldMs + 500);
    CHECK(!pad.quick.open());
}

void closesItselfWhenLeftAlone()
{
    Pad pad;
    pad.openMenu();
    pad.hold(0, menu::IdleCloseMs - 200);
    CHECK(pad.quick.open());
    pad.hold(0, 400);
    CHECK(!pad.quick.open());
}

void activityKeepsItOpen()
{
    Pad pad;
    pad.openMenu();
    for (int i = 0; i < 4; ++i)
    {
        pad.hold(0, menu::IdleCloseMs - 2000);
        pad.press(Right);
    }
    CHECK(pad.quick.open());
}

void disabledPassesHomeThrough()
{
    Pad pad;
    pad.quick.setEnabled(false);
    pad.hold(Home, menu::OpenHoldMs + 500);
    CHECK(!pad.quick.open());
    CHECK(pad.last.buttons == Home);
}

void resetCloses()
{
    Pad pad;
    pad.openMenu();
    pad.quick.reset();
    CHECK(!pad.quick.open());
}

void parsesItems()
{
    bool enabled = false;
    std::vector<Id> items;
    QString error;
    CHECK(menu::parseItems(" Volume , brightness", enabled, items, error));
    CHECK(enabled && items == std::vector<Id>({Id::Volume, Id::Brightness}));
    CHECK(menu::parseItems("off", enabled, items, error));
    CHECK(!enabled);
    CHECK(!menu::parseItems("volume, bass", enabled, items, error) && error.contains("bass"));
    CHECK(!menu::parseItems("mute,mute", enabled, items, error));
    CHECK(!menu::parseItems(" , ", enabled, items, error));
    CHECK(menu::defaultItems().size() == 4);
}
} // namespace

int main()
{
    shortTapReachesTheGameAfterRelease();
    longHoldOpensAndCaptures();
    tapWithAnotherButtonHeldReachesTheGame();
    disablingWhileOpenKeepsHeldButtonsBack();
    comboDoesNotOpen();
    buttonHeldBeforeHomeDoesNotOpen();
    navigatesAndChangesValues();
    stickNavigatesOnceForEachPush();
    volumeLevelsMatchTheBoost();
    bClosesAndDoesNotLeak();
    homeClosesOnlyAfterItWasReleased();
    doesNotReopenWhileHomeStaysDown();
    closesItselfWhenLeftAlone();
    activityKeepsItOpen();
    disabledPassesHomeThrough();
    resetCloses();
    parsesItems();
    if (test::failures)
    {
        std::fprintf(stderr, "%d check(s) failed\n", test::failures);
        return 1;
    }
    std::puts("all quick menu tests passed");
    return 0;
}
