#pragma once
#include <QImage>
#include <QList>
#include <QString>

namespace video {
enum class Icon { Brightness, Volume, Rumble, Mute };

struct MenuTile {
    QString label;
    Icon icon = Icon::Brightness;
    int level = -1; // 0 to `levels` for a stepper, -1 for none
    int levels = 5;
    int on = -1; // 1 or 0 for a toggle, -1 for none
    bool operator==(const MenuTile& o) const
    {
        return label == o.label && icon == o.icon && level == o.level && levels == o.levels &&
               on == o.on;
    }
};

enum class Button { LeftRight, UpDown, A, B };

// What a button does, for the bottom bar.
struct MenuHint {
    Button button = Button::A;
    QString text;
    bool operator==(const MenuHint& o) const { return button == o.button && text == o.text; }
};

struct MenuView {
    QString title, clock;
    int battery = 0; // 1 to 6, or 0 if unknown
    bool charging = false;
    QList<MenuTile> tiles;
    int selected = 0;
    QList<MenuHint> hints;
    bool operator==(const MenuView& o) const
    {
        return title == o.title && clock == o.clock && battery == o.battery &&
               charging == o.charging && tiles == o.tiles && selected == o.selected &&
               hints == o.hints;
    }
};

// Draws onto a picture of the stream's size.
void drawMenu(QImage& image, const MenuView& view);
} // namespace video
