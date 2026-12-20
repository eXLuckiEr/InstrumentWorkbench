#pragma once
#include <QByteArray>
#include <QList>
#include <QString>

// Pure helpers of the console's hex mode (no widgets, easy to test).
namespace hexutil {

// "48 65 6C 6C 6F", "0x48,0x65", "48:65:6c", "A B C" (a single digit is one byte) -> bytes.
// Returns false and fills `error` (translated) on bad input or when nothing was given.
bool parse(const QString &text, QByteArray *out, QString *error);

constexpr int kBytesPerRow = 16;

// One dump row: "0010  48 65 6C 6C 6F 20 77 6F  72 6C 64 0A              |Hello world.|".
// `row` holds up to `perRow` bytes; shorter rows are padded so the ASCII column stays aligned.
// There is an extra space after every 8 bytes. With `ascii` off the "|...|" column is left out.
QString formatRow(qint64 offset, const QByteArray &row, int perRow = kBytesPerRow, bool ascii = true);

// The control characters worth marking in a stream: CR, LF, Tab, ESC and Ctrl+C.
inline bool isSpecialByte(uchar c)
{
    return c == 0x0D || c == 0x0A || c == 0x09 || c == 0x1B || c == 0x03;
}

// Runs of bytes that share a tag, as ranges of the text formatRow() returns for the same arguments. `tags` has one
// entry per byte of the row, -1 = nothing. A run gives one range in the hex column (from its first "XX" to its
// last, the spaces between included) and, with `ascii`, one in the text column.
struct Span
{
    int start;
    int length;
    int tag;
};
QList<Span> tagSpans(qint64 offset, int perRow, bool ascii, const QList<int> &tags);

} // namespace hexutil
