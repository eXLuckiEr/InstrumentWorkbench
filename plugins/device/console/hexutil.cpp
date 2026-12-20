#include "hexutil.h"

#include <QCoreApplication>
#include <QRegularExpression>

namespace hexutil {

bool parse(const QString &text, QByteArray *out, QString *error)
{
    static const QRegularExpression sep(QStringLiteral("[\\s,;:\\-]+"));
    static const QRegularExpression hexOnly(QStringLiteral("^[0-9A-Fa-f]+$"));
    QByteArray result;
    const QStringList tokens = text.split(sep, Qt::SkipEmptyParts);
    for (QString tok : tokens) {
        if (tok.startsWith(QLatin1String("0x"), Qt::CaseInsensitive))
            tok.remove(0, 2);
        const bool valid = !tok.isEmpty() && hexOnly.match(tok).hasMatch()
                           && (tok.size() == 1 || tok.size() % 2 == 0);
        if (!valid) {
            if (error)
                *error = QCoreApplication::translate("hexutil", "Not a hex byte sequence: \"%1\"").arg(tok);
            return false;
        }
        if (tok.size() == 1)
            tok.prepend(QLatin1Char('0'));
        result += QByteArray::fromHex(tok.toLatin1());
    }
    if (result.isEmpty()) {
        if (error)
            *error = QCoreApplication::translate("hexutil", "Nothing to send");
        return false;
    }
    *out = result;
    return true;
}

QString formatRow(qint64 offset, const QByteArray &row, int perRow, bool ascii)
{
    if (perRow < 1)
        perRow = kBytesPerRow;
    QString hex;
    QString text;
    for (int i = 0; i < perRow; ++i) {
        if (i < row.size()) {
            const uchar c = uchar(row.at(i));
            hex += QStringLiteral("%1 ").arg(uint(c), 2, 16, QLatin1Char('0')).toUpper();
            text += (c >= 0x20 && c < 0x7f) ? QChar(c) : QLatin1Char('.');
        } else {
            hex += QStringLiteral("   ");
        }
        if (i % 8 == 7 && i != perRow - 1)
            hex += QLatin1Char(' ');
    }
    const QString off = QStringLiteral("%1").arg(offset, 4, 16, QLatin1Char('0')).toUpper();
    if (!ascii)
        return QStringLiteral("%1  %2").arg(off, hex.trimmed());
    return QStringLiteral("%1  %2 |%3|").arg(off, hex, text);
}

QList<Span> tagSpans(qint64 offset, int perRow, bool ascii, const QList<int> &tags)
{
    if (perRow < 1)
        perRow = kBytesPerRow;
    QList<Span> out;
    const int offDigits = qMax(4, int(QString::number(offset, 16).size()));
    const int hexStart = offDigits + 2;
    const int hexLen = perRow * 3 + (perRow - 1) / 8;       // as built by formatRow()
    const int textStart = hexStart + hexLen + 2;            // " |"
    auto cell = [&](int i) { return hexStart + i * 3 + i / 8; };

    const int n = qMin(int(tags.size()), perRow);
    QList<Span> text;
    for (int i = 0; i < n;) {
        if (tags.at(i) < 0) {
            ++i;
            continue;
        }
        int j = i;
        while (j + 1 < n && tags.at(j + 1) == tags.at(i))
            ++j;
        out.append({cell(i), cell(j) + 2 - cell(i), tags.at(i)});
        if (ascii)
            text.append({textStart + i, j - i + 1, tags.at(i)});
        i = j + 1;
    }
    out += text;       // the text column is to the right of the hex column: still in order
    return out;
}

} // namespace hexutil
