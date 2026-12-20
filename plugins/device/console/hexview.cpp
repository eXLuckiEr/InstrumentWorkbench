#include "hexview.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QTimer>
#include <QTextBlock>
#include <QTextBlockFormat>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QVBoxLayout>

#include "hexutil.h"
#include "logcolors.h"

namespace {
constexpr int kGapMs = 200;         // silence that starts a new dump
constexpr int kMaxBlocks = 20000;
constexpr qint64 kMaxBytes = 2 << 20;   // kept for redrawing; the oldest dumps go first
}

HexView::HexView(QWidget *parent) : QWidget(parent)
{
    m_log = new QPlainTextEdit;
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(kMaxBlocks);
    m_log->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_log->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));

    m_showTx = new QCheckBox(tr("Show sent data"));
    m_showTx->setChecked(true);
    m_width = new QComboBox;
    for (const int n : {8, 16, 24, 32})
        m_width->addItem(tr("%1 bytes per row").arg(n), n);
    m_width->setCurrentIndex(m_width->findData(hexutil::kBytesPerRow));
    m_width->setToolTip(tr("Bytes shown in one row of the dump"));
    m_ascii = new QCheckBox(tr("ASCII"));
    m_ascii->setChecked(true);
    m_ascii->setToolTip(tr("Show the text column (printable characters, \".\" for the rest)"));
    m_showTime = new QCheckBox(tr("Time"));
    m_showTime->setChecked(true);
    m_showTime->setToolTip(tr("Time stamp in the header of every dump"));
    m_showDir = new QCheckBox(tr("RX/TX"));
    m_showDir->setChecked(true);
    m_showDir->setToolTip(tr("Direction in the header of every dump. With both markers off there are no headers"));
    m_colour = new QCheckBox(tr("Colours"));
    m_colour->setChecked(true);
    m_colour->setToolTip(tr("Tint the lines of received and sent data differently"));
    m_special = new QCheckBox(tr("Ctrl chars"));
    m_special->setChecked(true);
    m_special->setToolTip(tr("Mark CR, LF, Tab, ESC and Ctrl+C"));
    m_find = new QCheckBox(tr("Find"));
    m_find->setToolTip(tr("Show a line to enter byte sequences (frame headers) that are painted in the dump"));
    auto *clearBtn = new QPushButton(tr("Clear"));

    auto *top = new QHBoxLayout;
    top->addWidget(m_showTx);
    top->addWidget(m_width);
    top->addWidget(m_ascii);
    top->addWidget(m_showTime);
    top->addWidget(m_showDir);
    top->addWidget(m_colour);
    top->addWidget(m_special);
    top->addWidget(m_find);
    top->addStretch(1);
    top->addWidget(clearBtn);

    m_marks = new QLineEdit;
    m_marks->setVisible(false);
    m_marks->setClearButtonEnabled(true);
    m_marks->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_marks->setPlaceholderText(tr("Mark sequences, e.g. AA 55 | 7E 01"));
    m_marks->setToolTip(tr("Hex bytes to find and paint in the dump (a frame header, say). Separate several "
                           "sequences with \"|\"; each of the first four has its own colour. A sequence "
                           "split across two rows is found too."));
    m_markTimer = new QTimer(this);
    m_markTimer->setSingleShot(true);
    m_markTimer->setInterval(300);   // not on every key: the dump is redrawn
    connect(m_markTimer, &QTimer::timeout, this, &HexView::applyMarks);
    connect(m_find, &QCheckBox::toggled, this, [this](bool on) {
        m_marks->setVisible(on);
        if (on)
            m_marks->setFocus();
        applyMarks();
    });
    connect(m_marks, &QLineEdit::textChanged, m_markTimer, qOverload<>(&QTimer::start));

    m_input = new QLineEdit;
    m_input->setPlaceholderText(tr("Hex bytes, e.g. 48 65 6C 6C 6F or 0x48, 0x65"));
    m_input->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    auto *sendBtn = new QPushButton(tr("Send"));
    m_error = new QLabel;
    m_error->setStyleSheet(QStringLiteral("color: #c62828;"));
    m_error->hide();

    m_sendRow = new QWidget;
    auto *row = new QHBoxLayout(m_sendRow);
    row->setContentsMargins(0, 0, 0, 0);
    row->addWidget(m_input, 1);
    row->addWidget(sendBtn);

    auto *root = new QVBoxLayout(this);
    root->addLayout(top);
    root->addWidget(m_marks);
    root->addWidget(m_log, 1);
    root->addWidget(m_sendRow);
    root->addWidget(m_error);

    connect(clearBtn, &QPushButton::clicked, this, [this] {
        m_log->clear();
        m_segments.clear();
        m_total = 0;
        m_dir = -1;
    });
    connect(m_width, &QComboBox::currentIndexChanged, this, [this] {
        rerender();
        emit layoutChanged();
    });
    for (QCheckBox *cb : {m_ascii, m_showTime, m_showDir, m_colour, m_special})
        connect(cb, &QCheckBox::toggled, this, [this] {
            rerender();
            emit layoutChanged();
        });
    connect(sendBtn, &QPushButton::clicked, this, &HexView::send);
    connect(m_input, &QLineEdit::returnPressed, this, &HexView::send);
    connect(m_input, &QLineEdit::textEdited, m_error, &QLabel::hide);
}

void HexView::setSendEnabled(bool on)
{
    m_sendRow->setEnabled(on);
}

void HexView::send()
{
    QByteArray data;
    QString err;
    if (!hexutil::parse(m_input->text(), &data, &err)) {
        m_error->setText(err);
        m_error->show();
        return;
    }
    m_error->hide();
    emit sendRequested(data);
    m_input->clear();
}

int HexView::bytesPerRow() const
{
    return m_width->currentData().toInt();
}

void HexView::setBytesPerRow(int n)
{
    const int i = m_width->findData(n);
    if (i >= 0)
        m_width->setCurrentIndex(i);
}

bool HexView::showAscii() const
{
    return m_ascii->isChecked();
}

void HexView::setShowAscii(bool on)
{
    m_ascii->setChecked(on);
}

bool HexView::showTime() const { return m_showTime->isChecked(); }
bool HexView::showDir() const { return m_showDir->isChecked(); }
void HexView::setShowTime(bool on) { m_showTime->setChecked(on); }
void HexView::setShowDir(bool on) { m_showDir->setChecked(on); }
bool HexView::colourDirections() const { return m_colour->isChecked(); }
bool HexView::markSpecial() const { return m_special->isChecked(); }
void HexView::setColourDirections(bool on) { m_colour->setChecked(on); }
void HexView::setMarkSpecial(bool on) { m_special->setChecked(on); }

QString HexView::header(const Segment &seg) const
{
    QStringList parts;
    if (showTime())
        parts << QLatin1Char('[') + seg.time + QLatin1Char(']');
    if (showDir())
        parts << seg.dir;
    return parts.join(QLatin1Char(' '));
}

// A new line of the log. The first line reuses the empty block a cleared document starts with.
void HexView::startBlock(QTextCursor &c, bool tx) const
{
    QTextBlockFormat bf;
    if (colourDirections())
        bf.setBackground(logcolors::background(palette(), tx));
    if (m_log->document()->isEmpty())
        c.setBlockFormat(bf);
    else
        c.insertBlock(bf, QTextCharFormat());
}

bool HexView::findEnabled() const
{
    return m_find->isChecked();
}

void HexView::setFindEnabled(bool on)
{
    m_find->setChecked(on);
}

QString HexView::marks() const
{
    return m_marks->text();
}

void HexView::setMarks(const QString &text)
{
    m_markTimer->stop();
    QSignalBlocker block(m_marks);
    m_marks->setText(text);
    applyMarks();
}

void HexView::applyMarks()
{
    m_patterns.clear();
    bool bad = false;
    // Off: the text stays in the line (and is remembered), nothing is painted.
    const QStringList parts = findEnabled() ? m_marks->text().split(QLatin1Char('|'), Qt::SkipEmptyParts)
                                            : QStringList();
    for (const QString &part : parts) {
        if (part.trimmed().isEmpty())
            continue;
        QByteArray bytes;
        if (hexutil::parse(part, &bytes, nullptr) && m_patterns.size() < 8)
            m_patterns.emplace_back(bytes.cbegin(), bytes.cend());
        else
            bad = true;
    }
    m_marks->setStyleSheet(bad ? QStringLiteral("color: #c62828;") : QString());
    rerender();
    emit layoutChanged();
}

// The text of one row at the cursor, with the user's sequences and the control bytes painted.
void HexView::writeRow(QTextCursor &c, const Segment &seg, int row) const
{
    const int w = bytesPerRow();
    const bool ascii = showAscii();
    const qint64 pos = qint64(row) * w;
    const QByteArray bytes = seg.data.mid(int(pos), w);
    const QString text = hexutil::formatRow(pos, bytes, w, ascii);

    // Tag of each byte: its sequence (0..), -2 for a control byte, -1 for nothing.
    QList<int> tg;
    bool any = false;
    const std::vector<int> found = seqmatch::tags(reinterpret_cast<const uint8_t *>(seg.data.constData()),
                                                  size_t(seg.data.size()), size_t(pos), size_t(bytes.size()),
                                                  m_patterns);
    for (int i = 0; i < bytes.size(); ++i) {
        int t = found[size_t(i)];
        if (t < 0 && markSpecial() && hexutil::isSpecialByte(uchar(bytes.at(i))))
            t = -2;
        tg << t;
        any = any || t != -1;
    }

    // insertText(text) alone would continue the format of the character before it: always give one.
    const QTextCharFormat plain;
    if (!any) {
        c.insertText(text, plain);
        return;
    }
    QTextCharFormat special;
    special.setForeground(logcolors::special(palette()));
    special.setFontWeight(QFont::Bold);
    int done = 0;
    for (const hexutil::Span &sp : hexutil::tagSpans(pos, w, ascii, tg)) {
        c.insertText(text.mid(done, sp.start - done), plain);
        QTextCharFormat f = special;
        if (sp.tag >= 0) {
            f = QTextCharFormat();
            f.setBackground(logcolors::sequence(palette(), sp.tag));
            f.setForeground(palette().color(QPalette::Text));
            f.setFontWeight(QFont::Bold);
        }
        c.insertText(text.mid(sp.start, sp.length), f);
        done = sp.start + sp.length;
    }
    c.insertText(text.mid(done), plain);
}

// The rows of `seg` from row number `fromRow` on, one block each (the cursor is at the end of a block that is
// to take the first row when `fromRow` continues a row that is already there).
void HexView::writeSegment(QTextCursor &c, const Segment &seg, int fromRow) const
{
    const bool tx = seg.dir == QLatin1String("TX");
    const int w = bytesPerRow();
    for (int r = fromRow; qint64(r) * w < seg.data.size(); ++r) {
        startBlock(c, tx);
        writeRow(c, seg, r);
    }
}

void HexView::rerender()
{
    QScrollBar *sb = m_log->verticalScrollBar();
    const bool atBottom = sb->value() >= sb->maximum() - 2;
    const int keep = sb->value();

    // Only what the log can hold is worth drawing: start from the newest segment and go back.
    const int w = bytesPerRow();
    qint64 lines = 0;
    int first = m_segments.size();
    while (first > 0 && lines < kMaxBlocks) {
        --first;
        lines += 1 + (m_segments.at(first).data.size() + w - 1) / w;
    }

    m_log->clear();
    QTextCursor c(m_log->document());
    c.beginEditBlock();
    for (int i = first; i < m_segments.size(); ++i) {
        const Segment &seg = m_segments.at(i);
        const QString h = header(seg);
        if (!h.isEmpty()) {
            startBlock(c, seg.dir == QLatin1String("TX"));
            c.insertText(h, QTextCharFormat());
        }
        writeSegment(c, seg, 0);
    }
    c.endEditBlock();
    sb->setValue(atBottom ? sb->maximum() : qMin(keep, sb->maximum()));
}

void HexView::appendData(bool tx, const QByteArray &data)
{
    if (data.isEmpty() || (tx && !m_showTx->isChecked()))
        return;

    QScrollBar *sb = m_log->verticalScrollBar();
    const bool atBottom = sb->value() >= sb->maximum() - 2;
    QTextCursor c(m_log->document());
    c.movePosition(QTextCursor::End);

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (m_dir != int(tx) || now - m_lastMs > kGapMs || m_segments.isEmpty()) {
        Segment seg;
        seg.time = QTime::currentTime().toString(QStringLiteral("HH:mm:ss.zzz"));
        seg.dir = tx ? QStringLiteral("TX") : QStringLiteral("RX");
        m_segments.append(seg);
        const QString h = header(seg);
        if (!h.isEmpty()) {
            startBlock(c, tx);
            c.insertText(h, QTextCharFormat());
        }
        m_dir = int(tx);
    }
    m_lastMs = now;

    Segment &seg = m_segments.last();
    const int w = bytesPerRow();
    const int before = int(seg.data.size());
    seg.data += data;
    m_total += data.size();

    // A sequence cut by the end of the previous data may be completed now, and the last row may have been
    // partly filled: write again the rows that can have changed (the last lines of the log).
    const int back = int(seqmatch::maxLength(m_patterns)) > 1 ? int(seqmatch::maxLength(m_patterns)) - 1 : 0;
    int firstRow = qMax(0, before - back) / w;
    const int existing = (before + w - 1) / w;
    const int redo = qMin(existing - firstRow, m_log->document()->blockCount());

    c.beginEditBlock();
    if (redo > 0) {
        const QTextBlock b = m_log->document()->findBlockByNumber(m_log->document()->blockCount() - redo);
        c.setPosition(b.position());
        c.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
        c.removeSelectedText();        // leaves the first of these lines, empty and with its tint
        writeRow(c, seg, firstRow);
        ++firstRow;
        c.movePosition(QTextCursor::End);
    }
    writeSegment(c, seg, firstRow);
    c.endEditBlock();

    if (m_total > kMaxBytes) {
        while (m_total > kMaxBytes * 3 / 4 && m_segments.size() > 1) {
            m_total -= m_segments.first().data.size();
            m_segments.removeFirst();
        }
        rerender();
    } else if (atBottom) {
        sb->setValue(sb->maximum());
    }
}
