#pragma once
#include <QColor>
#include <QPalette>

// Colours of the Line and Hex logs. Taken from the palette, so both light and dark themes stay readable.
namespace logcolors {

inline QColor mix(const QColor &a, const QColor &b, double t)
{
    return QColor::fromRgbF(a.redF() * (1 - t) + b.redF() * t,
                            a.greenF() * (1 - t) + b.greenF() * t,
                            a.blueF() * (1 - t) + b.blueF() * t);
}

// Tint of the lines of received (RX) / sent (TX) data: the background with a little green / blue.
inline QColor background(const QPalette &pal, bool tx)
{
    const QColor base = pal.color(QPalette::Base);
    return mix(base, tx ? QColor(0x3c, 0x78, 0xdc) : QColor(0x3c, 0xaa, 0x5a), 0.16);
}

// Control characters (CR, LF, Tab, ESC, Ctrl+C).
inline QColor special(const QPalette &pal)
{
    return pal.color(QPalette::Base).lightness() < 128 ? QColor(0xff, 0xb7, 0x4d) : QColor(0xb4, 0x50, 0x00);
}

// The user's sequences (frame headers): up to four hues, stronger than the RX/TX tint so they stand out.
inline QColor sequence(const QPalette &pal, int index)
{
    static const QColor hues[] = {QColor(0xe6, 0xb4, 0x00), QColor(0xd2, 0x3c, 0xc8),
                                  QColor(0x00, 0xb4, 0xd2), QColor(0xe6, 0x46, 0x46)};
    return mix(pal.color(QPalette::Base), hues[index % 4], 0.5);
}

} // namespace logcolors
