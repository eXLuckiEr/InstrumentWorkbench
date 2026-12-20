#pragma once
#include <QByteArray>
#include <QList>
#include <QString>
#include <QWidget>
#include <vector>

#include "seqmatch.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QTextCursor;
class QTimer;

// Hex dump of everything received/sent plus a line to send raw bytes.
// Consecutive data of one direction is merged into one dump (a new header starts when the
// direction changes or the line was silent for a moment).
class HexView : public QWidget
{
    Q_OBJECT
public:
    explicit HexView(QWidget *parent = nullptr);

    void appendData(bool tx, const QByteArray &data);
    void setSendEnabled(bool on);

    // Layout of the dump: bytes in a row (8, 16, 24, 32) and the "|text|" column. Changing it redraws
    // everything already received.
    int bytesPerRow() const;
    void setBytesPerRow(int n);
    bool showAscii() const;
    bool showTime() const;
    bool showDir() const;
    void setShowTime(bool on);
    void setShowDir(bool on);
    bool colourDirections() const;
    bool markSpecial() const;
    void setColourDirections(bool on);
    void setMarkSpecial(bool on);
    // Sequences of bytes to find in the stream and paint, e.g. "AA 55 | 7E 01": hex bytes as in the send line,
    // several sequences separated by "|" (up to 8; the first four have their own colours).
    bool findEnabled() const;            // the "Find" check box: the line is shown and the sequences are painted
    void setFindEnabled(bool on);
    QString marks() const;
    void setMarks(const QString &text);
    void setShowAscii(bool on);

signals:
    void sendRequested(const QByteArray &data);
    void layoutChanged();      // the user changed width, ASCII or a marker

private:
    struct Segment {
        QString time;          // "12:00:01.123"
        QString dir;           // "RX" / "TX"
        QByteArray data;
    };

    void send();
    QString header(const Segment &seg) const;   // empty when both markers are off
    void rerender();
    void startBlock(QTextCursor &c, bool tx) const;                 // new line of the log, tinted for RX/TX
    void writeRow(QTextCursor &c, const Segment &seg, int row) const; // text of one dump row, marks painted
    void applyMarks();                                                // parse the sequences, redraw
    void writeSegment(QTextCursor &c, const Segment &seg, int fromRow) const;

    QPlainTextEdit *m_log;
    QCheckBox *m_showTx;
    QCheckBox *m_ascii;
    QCheckBox *m_showTime;
    QCheckBox *m_showDir;
    QCheckBox *m_colour;
    QCheckBox *m_special;
    QCheckBox *m_find;
    QLineEdit *m_marks;
    QTimer *m_markTimer;
    std::vector<seqmatch::Pattern> m_patterns;
    QComboBox *m_width;
    QLineEdit *m_input;
    QLabel *m_error;
    QWidget *m_sendRow;

    QList<Segment> m_segments; // everything shown: the dump is rebuilt from it when the layout changes
    qint64 m_total = 0;        // bytes in m_segments
    int m_dir = -1;            // 0 = RX, 1 = TX, -1 = nothing yet
    qint64 m_lastMs = 0;
};
