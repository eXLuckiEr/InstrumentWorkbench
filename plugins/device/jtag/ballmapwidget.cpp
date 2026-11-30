#include "ballmapwidget.h"

#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QRegularExpression>
#include <QToolButton>
#include <QToolTip>
#include <QVariantMap>
#include <algorithm>
#include <cmath>

namespace {
constexpr qint64 kRecentMs = 900;
constexpr int kLeft = 30, kTop = 22, kEdge = 8;
constexpr double kMinCell = 9;
}

BallMapWidget::BallMapWidget(QWidget *parent) : QWidget(parent)
{
    m_clock.start();
    setMouseTracking(true);
    setMinimumSize(200, 150);

    m_help = new QToolButton(this);
    m_help->setText(QStringLiteral("?"));
    m_help->setToolTip(tr("What the colors mean"));
    m_help->setAutoRaise(true);
    m_help->setFixedSize(24, 24);
    connect(m_help, &QToolButton::clicked, this, &BallMapWidget::showLegend);
}

void BallMapWidget::resizeEvent(QResizeEvent *)
{
    m_help->move(width() - m_help->width() - 4, 2);
}

// The colors of paintEvent.
void BallMapWidget::showLegend()
{
    QMessageBox::information(
        this, tr("Package: colors"),
        QStringLiteral("<table cellspacing='6'>"
                       "<tr><td style='color:#4285f4'>&#9679;</td><td>%1</td></tr>"
                       "<tr><td style='color:#4caf50'>&#9679;</td><td>%2</td></tr>"
                       "<tr><td style='color:#9e9e9e'>&#9679;</td><td>%3</td></tr>"
                       "<tr><td style='color:#ff6d00'>&#9711;</td><td>%4</td></tr>"
                       "<tr><td style='color:#ffd600'>&#9711;</td><td>%5</td></tr>"
                       "<tr><td style='color:#c8c8c8'>&#9679;</td><td>%6</td></tr>"
                       "</table>")
            .arg(tr("level 0"), tr("level 1"), tr("level unknown"), tr("ring: the pin is driven by the device"),
                 tr("yellow ring: the pin has just changed"), tr("pale: not read (power, ground, configuration)")));
}

void BallMapWidget::setBalls(const QVariantList &balls)
{
    m_all.clear();
    for (const QVariant &v : balls) {
        const QVariantMap m = v.toMap();
        Ball b;
        b.dev = m.value(QStringLiteral("dev")).toInt();
        b.name = m.value(QStringLiteral("ball")).toString();
        b.port = m.value(QStringLiteral("port")).toString();
        b.net = m.value(QStringLiteral("net")).toString();
        b.index = m.value(QStringLiteral("index"), -1).toInt();
        b.pin = m.value(QStringLiteral("pin"), -1).toInt();
        if (!b.name.isEmpty())
            m_all.append(b);
    }
    m_values.clear();
    m_changedAt.clear();
    m_haveValues = false;
    layoutBalls();
    update();
}

void BallMapWidget::setDevice(int dev)
{
    m_device = dev;
    layoutBalls();
    update();
}

// Places the balls of the chosen device. Names like A1 / AB22: letters make the row (ordered by length, then
// alphabet, so the letters that a package skips need no care), the number is the column. Names that are only numbers
// are pins of a QFP/QFN: pin 1 at the top left, then down the left side, along the bottom, up the right side.
// Anything else is laid in a square in the order of the names.
void BallMapWidget::layoutBalls()
{
    m_shown.clear();
    m_rows = m_cols = 0;
    m_frame = false;
    for (const Ball &b : std::as_const(m_all))
        if (m_device < 0 || b.dev == m_device)
            m_shown.append(b);
    if (m_shown.isEmpty())
        return;

    static const QRegularExpression grid(QStringLiteral("^([A-Za-z]+)(\\d+)$"));
    static const QRegularExpression number(QStringLiteral("^\\d+$"));
    bool allGrid = true, allNumber = true;
    for (const Ball &b : std::as_const(m_shown)) {
        allGrid = allGrid && grid.match(b.name).hasMatch();
        allNumber = allNumber && number.match(b.name).hasMatch();
    }

    if (allGrid) {
        QStringList letters;
        for (const Ball &b : std::as_const(m_shown)) {
            const QString l = grid.match(b.name).captured(1).toUpper();
            if (!letters.contains(l))
                letters.append(l);
        }
        std::sort(letters.begin(), letters.end(), [](const QString &a, const QString &b) {
            return a.size() != b.size() ? a.size() < b.size() : a < b;
        });
        int minCol = 1 << 30, maxCol = 0;
        for (Ball &b : m_shown) {
            const auto mt = grid.match(b.name);
            b.row = int(letters.indexOf(mt.captured(1).toUpper()));
            b.col = mt.captured(2).toInt();
            minCol = std::min(minCol, b.col);
            maxCol = std::max(maxCol, b.col);
        }
        for (Ball &b : m_shown)
            b.col -= minCol;
        m_rows = int(letters.size());
        m_cols = maxCol - minCol + 1;
    } else if (allNumber) {
        int n = 0;
        for (const Ball &b : std::as_const(m_shown))
            n = std::max(n, b.name.toInt());
        const int side = std::max(1, (n + 3) / 4);
        for (Ball &b : m_shown) {
            const int k = std::max(0, b.name.toInt() - 1);
            const int s = std::min(k / side, 3), pos = k % side;
            switch (s) {
            case 0: b.col = 0;          b.row = 1 + pos;    break;   // left side, downwards
            case 1: b.row = side + 1;   b.col = 1 + pos;    break;   // bottom, to the right
            case 2: b.col = side + 1;   b.row = side - pos; break;   // right side, upwards
            default: b.row = 0;         b.col = side - pos; break;   // top, to the left
            }
        }
        m_rows = m_cols = side + 2;
        m_frame = true;
    } else {
        std::sort(m_shown.begin(), m_shown.end(), [](const Ball &a, const Ball &b) { return a.name < b.name; });
        const int n = int(m_shown.size());
        m_cols = std::max(1, int(std::ceil(std::sqrt(double(n)))));
        m_rows = (n + m_cols - 1) / m_cols;
        for (int i = 0; i < n; ++i) {
            m_shown[i].row = i / m_cols;
            m_shown[i].col = i % m_cols;
        }
    }
    setMinimumSize(int(m_cols * kMinCell) + kLeft + kEdge, int(m_rows * kMinCell) + kTop + kEdge);
}

void BallMapWidget::setValues(const QByteArray &values)
{
    int pins = 0;
    for (const Ball &b : std::as_const(m_all))
        pins = std::max(pins, b.pin + 1);
    if (values.size() < pins)
        return;   // the list and the values come from different moments: wait for the next ones
    const qint64 now = m_clock.elapsed();
    if (m_values.size() != values.size()) {
        m_values.fill(0, values.size());
        m_changedAt.fill(-1000000, values.size());
        m_haveValues = false;
    }
    for (int i = 0; i < values.size(); ++i) {
        const uint8_t v = uint8_t(values[i]);
        if (m_haveValues && v != m_values[i])
            m_changedAt[i] = now;
        m_values[i] = v;
    }
    m_haveValues = true;
    update();
}

void BallMapWidget::refreshRecent()
{
    const qint64 now = m_clock.elapsed();
    for (qint64 t : std::as_const(m_changedAt))
        if (now - t < kRecentMs + 400) {
            update();
            return;
        }
}

void BallMapWidget::resetChanges()
{
    m_changedAt.fill(-1000000, m_changedAt.size());
    update();
}

BallMapWidget::Metrics BallMapWidget::metrics() const
{
    Metrics m;
    if (m_rows == 0 || m_cols == 0)
        return m;
    const double w = width() - kLeft - kEdge, h = height() - kTop - kEdge;
    m.cell = std::max(kMinCell, std::min(w / m_cols, h / m_rows));
    m.x0 = kLeft + std::max(0.0, (w - m.cell * m_cols) / 2);
    m.y0 = kTop;
    return m;
}

QPointF BallMapWidget::centre(const Ball &b, const Metrics &m) const
{
    return {m.x0 + (b.col + 0.5) * m.cell, m.y0 + (b.row + 0.5) * m.cell};
}

int BallMapWidget::ballAt(const QPointF &p) const
{
    const Metrics m = metrics();
    if (m.cell <= 0)
        return -1;
    for (int i = 0; i < m_shown.size(); ++i) {
        const QPointF c = centre(m_shown[i], m);
        if (std::hypot(c.x() - p.x(), c.y() - p.y()) <= m.cell * 0.45)
            return i;
    }
    return -1;
}

QString BallMapWidget::describe(const Ball &b) const
{
    QString text = b.name + QStringLiteral("  ") + b.port;
    if (b.index >= 0)
        text += QStringLiteral("(%1)").arg(b.index);
    if (!b.net.isEmpty())
        text += tr("\nnet: %1").arg(b.net);
    if (b.pin < 0 || !m_haveValues || b.pin >= m_values.size())
        return text + tr("\nnot read (power, ground, configuration, or no cell)");
    const int level = m_values[b.pin] & 3;
    text += tr("\nlevel: %1").arg(level == 2 ? QStringLiteral("?") : QString::number(level));
    text += (m_values[b.pin] & 4) ? tr("\ndriven by the device") : tr("\ninput");
    return text;
}

void BallMapWidget::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), palette().window());
    const Metrics m = metrics();
    if (m.cell <= 0) {
        p.setPen(palette().color(QPalette::PlaceholderText));
        p.drawText(rect(), Qt::AlignCenter, tr("No package: the BSDL file of the device has no pin map."));
        return;
    }

    // the outline of the package
    p.setPen(QPen(palette().color(QPalette::Mid), 1));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(QRectF(m.x0 - 2, m.y0 - 2, m.cell * m_cols + 4, m.cell * m_rows + 4), 4, 4);

    // labels of the rows and columns of a ball grid
    if (!m_frame && m.cell >= 12) {
        QFont f = font();
        f.setPixelSize(int(std::min(12.0, m.cell * 0.6)));
        p.setFont(f);
        p.setPen(palette().color(QPalette::PlaceholderText));
        QStringList letters(m_rows);
        static const QRegularExpression grid(QStringLiteral("^([A-Za-z]+)(\\d+)$"));
        for (const Ball &b : std::as_const(m_shown)) {
            const auto mt = grid.match(b.name);
            if (mt.hasMatch() && b.row < m_rows)
                letters[b.row] = mt.captured(1).toUpper();
        }
        for (int r = 0; r < m_rows; ++r)
            p.drawText(QRectF(0, m.y0 + r * m.cell, kLeft - 4, m.cell), Qt::AlignRight | Qt::AlignVCenter, letters[r]);
        int firstCol = 0;
        if (!m_shown.isEmpty()) {
            firstCol = 1 << 30;
            for (const Ball &b : std::as_const(m_shown)) {
                const auto mt = grid.match(b.name);
                if (mt.hasMatch())
                    firstCol = std::min(firstCol, mt.captured(2).toInt() - b.col);
            }
        }
        const int step = m.cell >= 22 ? 1 : (m.cell >= 14 ? 2 : 5);
        for (int c = 0; c < m_cols; c += step)
            p.drawText(QRectF(m.x0 + c * m.cell, 4, m.cell, kTop - 6), Qt::AlignCenter, QString::number(firstCol + c));
    }

    const qint64 now = m_clock.elapsed();
    const double radius = m.cell * 0.38;
    for (int i = 0; i < m_shown.size(); ++i) {
        const Ball &b = m_shown[i];
        const QPointF c = centre(b, m);
        QColor fill = palette().color(QPalette::Midlight);
        QPen pen(palette().color(QPalette::Mid), 1);
        const bool read = b.pin >= 0 && m_haveValues && b.pin < m_values.size();
        if (read) {
            const uint8_t v = m_values[b.pin];
            const int level = v & 3;
            fill = level == 0 ? QColor(66, 133, 244) : (level == 1 ? QColor(76, 175, 80) : QColor(158, 158, 158));
            pen = QPen(fill.darker(130), 1);
            if (v & 4)
                pen = QPen(QColor(255, 109, 0), std::max(2.0, m.cell * 0.1));
            if (now - m_changedAt[b.pin] < kRecentMs)
                pen = QPen(QColor(255, 214, 0), std::max(3.0, m.cell * 0.16));
        }
        p.setPen(pen);
        p.setBrush(fill);
        p.drawEllipse(c, radius, radius);
        if (i == m_hover) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(palette().color(QPalette::Highlight), 2));
            p.drawEllipse(c, radius + 2, radius + 2);
        }
    }
}

void BallMapWidget::mouseMoveEvent(QMouseEvent *e)
{
    const int i = ballAt(e->position());
    if (i != m_hover) {
        m_hover = i;
        update();
    }
    if (i >= 0)
        QToolTip::showText(e->globalPosition().toPoint(), describe(m_shown[i]), this);
    else
        QToolTip::hideText();
}

void BallMapWidget::mousePressEvent(QMouseEvent *e)
{
    const int i = ballAt(e->position());
    if (i >= 0 && e->button() == Qt::LeftButton)
        emit ballClicked(m_shown[i].name, m_shown[i].dev);
}

void BallMapWidget::leaveEvent(QEvent *)
{
    m_hover = -1;
    update();
}
