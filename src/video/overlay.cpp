#include "overlay.h"
#include "common/video_profile.h"
#include <QColor>
#include <QFont>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

namespace video {
namespace {
constexpr int Width = int(toffee::video::WIDTH), Height = int(toffee::video::HEIGHT);
constexpr int BackdropAlpha = 120; // 0 to 255
constexpr int TopBarHeight = 54;
constexpr int BottomBarHeight = 58;
constexpr int SideMargin = 40;
constexpr int TileMaxWidth = 150, TileHeight = 176, TileGap = 22, TileRadius = 22;
constexpr int SelectedGrow = 7;
constexpr int PipSize = 11, PipGap = 6;
constexpr int IconSize = 60;
constexpr int BatterySegments = 6;

// The colours of src/ui/qml/Main.qml.
const QColor Highlight("#f4c38a");
const QColor OnHighlight("#28221c");
const QColor BarFill(25, 25, 25, 240);
const QColor BarEdge("#353535");
const QColor TileFill("#303030");
const QColor TileEdge("#484848");
const QColor Text("#eeeeee");
const QColor Soft("#555555");
const QColor Muted("#b5b5b5");

QFont font(int pixels, QFont::Weight weight)
{
    QFont f("Segoe UI");
    f.setPixelSize(pixels);
    f.setWeight(weight);
    return f;
}

QPen round(const QColor& colour, double width)
{
    return QPen(colour, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
}

void speaker(QPainter& p, const QColor& colour)
{
    QPainterPath body;
    body.moveTo(-22, -9);
    body.lineTo(-11, -9);
    body.lineTo(2, -21);
    body.lineTo(2, 21);
    body.lineTo(-11, 9);
    body.lineTo(-22, 9);
    body.closeSubpath();
    p.setPen(Qt::NoPen);
    p.setBrush(colour);
    p.drawPath(body);
}

void arcs(QPainter& p, const QColor& colour, int count)
{
    p.setPen(round(colour, 3.5));
    p.setBrush(Qt::NoBrush);
    for (int i = 1; i <= count; ++i)
    {
        const double r = 8 + 9 * i;
        p.drawArc(QRectF(2 - r, -r, 2 * r, 2 * r), -45 * 16, 90 * 16);
    }
}

// Centred on the origin, about IconSize wide.
void drawIcon(QPainter& p, Icon icon, const QColor& colour, bool off)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    switch (icon)
    {
    case Icon::Brightness:
        p.setPen(Qt::NoPen);
        p.setBrush(colour);
        p.drawEllipse(QPointF(0, 0), 10.5, 10.5);
        p.setPen(round(colour, 3.5));
        for (int i = 0; i < 8; ++i)
        {
            const double a = i * M_PI / 4;
            p.drawLine(QPointF(std::cos(a) * 17, std::sin(a) * 17),
                       QPointF(std::cos(a) * 25, std::sin(a) * 25));
        }
        break;
    case Icon::Volume:
        p.translate(-4, 0);
        speaker(p, colour);
        arcs(p, colour, 2);
        break;
    case Icon::Mute:
        p.translate(-8, 0);
        speaker(p, colour);
        p.setPen(round(colour, 4));
        p.drawLine(QPointF(10, -10), QPointF(26, 10));
        p.drawLine(QPointF(26, -10), QPointF(10, 10));
        break;
    case Icon::Rumble:
        p.setPen(round(colour, 3.5));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(-10, -20, 20, 40), 5, 5);
        for (const int side : {-1, 1})
            for (int i = 0; i < 2; ++i)
            {
                const double x = side * (17 + 8 * i);
                p.drawLine(QPointF(x, -9 + 3 * i), QPointF(x, 9 - 3 * i));
            }
        if (off)
            p.drawLine(QPointF(-24, 22), QPointF(24, -22));
        break;
    }
    p.restore();
}

void drawBattery(QPainter& p, const QPointF& topLeft, int level, bool charging)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    constexpr double W = 46, H = 22;
    p.setPen(round(Text, 2));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(QRectF(topLeft, QSizeF(W, H)), 4, 4);
    p.setPen(Qt::NoPen);
    p.setBrush(Text);
    p.drawRect(QRectF(topLeft.x() + W + 1.5, topLeft.y() + 6, 3, H - 12));
    const double segment = (W - 8) / BatterySegments;
    p.setBrush(charging ? Highlight : Text);
    for (int i = 0; i < std::min(level, BatterySegments); ++i)
        p.drawRect(QRectF(topLeft.x() + 4 + i * segment + 1, topLeft.y() + 4, segment - 2, H - 8));
    p.restore();
}

// Centres what is visible of the text, not its line.
void drawCentred(QPainter& p, const QRectF& rect, const QString& text, const QFont& font,
                 const QColor& colour)
{
    QPainterPath path;
    path.addText(0, 0, font, text);
    path.translate(rect.center() - path.boundingRect().center());
    p.fillPath(path, colour);
}

void drawDpad(QPainter& p, const QRectF& rect, bool sideways)
{
    constexpr double Arm = 10, Radius = 2.5;
    const QPointF centre = rect.center();
    QPainterPath across, down;
    across.addRoundedRect(QRectF(rect.left(), centre.y() - Arm / 2, rect.width(), Arm), Radius,
                          Radius);
    down.addRoundedRect(QRectF(centre.x() - Arm / 2, rect.top(), Arm, rect.height()), Radius,
                        Radius);
    QPainterPath middle;
    middle.addRect(QRectF(centre.x() - Arm / 2, centre.y() - Arm / 2, Arm, Arm));
    p.fillPath(across.united(down), Soft);
    p.fillPath((sideways ? across : down).subtracted(middle), Highlight);
}

void drawTopBar(QPainter& p, const MenuView& view)
{
    p.setPen(Qt::NoPen);
    p.setBrush(BarFill);
    p.drawRect(0, 0, Width, TopBarHeight);
    p.setBrush(BarEdge);
    p.drawRect(0, TopBarHeight, Width, 2);

    p.setBrush(Highlight);
    p.drawRoundedRect(QRectF(SideMargin, 14, 26, 26), 8, 8);
    drawCentred(p, QRectF(SideMargin, 14, 26, 26), "T", font(18, QFont::Bold), OnHighlight);

    p.setPen(Highlight);
    p.setFont(font(24, QFont::DemiBold));
    p.drawText(QRectF(SideMargin + 38, 0, 400, TopBarHeight), Qt::AlignLeft | Qt::AlignVCenter,
               view.title);

    const double batteryX = Width - SideMargin - 52;
    if (view.battery > 0)
        drawBattery(p, QPointF(batteryX, 16), view.battery, view.charging);
    p.setPen(Text);
    p.setFont(font(24, QFont::Normal));
    const double clockRight = view.battery > 0 ? batteryX - 18 : Width - SideMargin;
    p.drawText(QRectF(clockRight - 120, 0, 120, TopBarHeight), Qt::AlignRight | Qt::AlignVCenter,
               view.clock);
}

void drawPips(QPainter& p, const QPointF& centre, int level, int levels)
{
    const double total = levels * PipSize + (levels - 1) * PipGap;
    double x = centre.x() - total / 2;
    p.setPen(Qt::NoPen);
    for (int i = 0; i < levels; ++i, x += PipSize + PipGap)
    {
        p.setBrush(i < level ? Highlight : Soft);
        p.drawEllipse(QRectF(x, centre.y() - PipSize / 2.0, PipSize, PipSize));
    }
}

void drawPill(QPainter& p, const QPointF& centre, bool on)
{
    const QRectF pill(centre.x() - 34, centre.y() - 14, 68, 28);
    p.setPen(Qt::NoPen);
    p.setBrush(on ? Highlight : Soft);
    p.drawRoundedRect(pill, 14, 14);
    drawCentred(p, pill, on ? "On" : "Off", font(17, QFont::DemiBold), on ? OnHighlight : Muted);
}

void drawTile(QPainter& p, const QRectF& rect, const MenuTile& tile, bool selected)
{
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, selected ? 70 : 45));
    p.drawRoundedRect(rect.translated(0, selected ? 7 : 5), TileRadius, TileRadius);

    p.setBrush(TileFill);
    p.setPen(selected ? QPen(Highlight, 4.5) : QPen(TileEdge, 1.5));
    p.drawRoundedRect(rect, TileRadius, TileRadius);

    const bool off = tile.on == 0;
    p.save();
    p.translate(rect.center().x(), rect.top() + 50);
    drawIcon(p, tile.icon, off ? Soft : Highlight, off);
    p.restore();

    p.setPen(Text);
    p.setFont(font(20, QFont::DemiBold));
    p.drawText(QRectF(rect.left(), rect.top() + 88, rect.width(), 30), Qt::AlignCenter, tile.label);

    const QPointF value(rect.center().x(), rect.bottom() - 30);
    if (tile.level >= 0)
        drawPips(p, value, tile.level, tile.levels);
    else if (tile.on >= 0)
        drawPill(p, value, tile.on == 1);
}

void drawHints(QPainter& p, const QList<MenuHint>& hints)
{
    const QRectF bar(0, Height - BottomBarHeight, Width, BottomBarHeight);
    p.setPen(Qt::NoPen);
    p.setBrush(BarFill);
    p.drawRect(bar);
    p.setBrush(BarEdge);
    p.drawRect(QRectF(0, bar.top() - 2, Width, 2));

    constexpr int Badge = 30, Space = 38;
    const QFont label = font(20, QFont::Normal);
    const QFontMetrics metrics(label);
    double total = 0;
    for (const auto& hint : hints)
        total += Badge + 10 + metrics.horizontalAdvance(hint.text) + Space;
    double x = (Width - (total - Space)) / 2;
    for (const auto& hint : hints)
    {
        const QRectF badge(x, bar.center().y() - Badge / 2.0, Badge, Badge);
        if (hint.button == Button::LeftRight || hint.button == Button::UpDown)
            drawDpad(p, badge, hint.button == Button::LeftRight);
        else
        {
            p.setPen(Qt::NoPen);
            p.setBrush(Soft);
            p.drawEllipse(badge);
            drawCentred(p, badge, hint.button == Button::A ? "A" : "B", font(19, QFont::Bold),
                        Text);
        }
        x += Badge + 10;
        p.setPen(Text);
        p.setFont(label);
        const int w = metrics.horizontalAdvance(hint.text);
        p.drawText(QRectF(x, bar.top(), w + 2, BottomBarHeight), Qt::AlignLeft | Qt::AlignVCenter,
                   hint.text);
        x += w + Space;
    }
}
} // namespace

void drawMenu(QImage& image, const MenuView& view)
{
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    p.fillRect(0, 0, Width, Height, QColor(0, 0, 0, BackdropAlpha));
    drawTopBar(p, view);

    const int count = int(view.tiles.size());
    if (count > 0)
    {
        const int available = Width - 2 * SideMargin - (count - 1) * TileGap;
        const int width = std::min(TileMaxWidth, available / count);
        const int total = count * width + (count - 1) * TileGap;
        const double left = (Width - total) / 2.0;
        const double top =
            TopBarHeight + (Height - TopBarHeight - BottomBarHeight - TileHeight) / 2.0;
        for (int i = 0; i < count; ++i)
        {
            QRectF rect(left + i * (width + TileGap), top, width, TileHeight);
            if (i == view.selected)
                rect.adjust(-SelectedGrow, -SelectedGrow, SelectedGrow, SelectedGrow);
            drawTile(p, rect, view.tiles[i], i == view.selected);
        }
    }
    drawHints(p, view.hints);
}
} // namespace video
