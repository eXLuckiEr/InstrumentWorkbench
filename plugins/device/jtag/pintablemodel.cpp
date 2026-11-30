#include "pintablemodel.h"

#include <QBrush>
#include <QColor>
#include <QVariantMap>

namespace {
constexpr qint64 kHighlightMs = 900;
}

PinTableModel::PinTableModel(QObject *parent) : QAbstractTableModel(parent)
{
    m_clock.start();
}

void PinTableModel::setPins(const QVariantList &pins)
{
    beginResetModel();
    m_pins.clear();
    for (const QVariant &v : pins) {
        const QVariantMap m = v.toMap();
        Pin p;
        p.dev = m.value(QStringLiteral("dev")).toInt();
        const int index = m.value(QStringLiteral("index")).toInt();
        p.port = m.value(QStringLiteral("port")).toString();
        if (index >= 0)
            p.port += QStringLiteral("(%1)").arg(index);
        p.ball = m.value(QStringLiteral("ball")).toString();
        p.net = m.value(QStringLiteral("net")).toString();
        m_pins.append(p);
    }
    m_values.fill(0, m_pins.size());
    m_changes.fill(0, m_pins.size());
    m_changedAt.fill(-1000000, m_pins.size());
    m_haveValues = false;
    m_rows = visibleRows();
    endResetModel();
}

void PinTableModel::setValues(const QByteArray &values)
{
    if (values.size() != m_pins.size()) {   // the list and the values are of different moments: wait for the next ones
        m_haveValues = false;
        return;
    }
    const qint64 now = m_clock.elapsed();
    for (int i = 0; i < values.size(); ++i) {
        const uint8_t v = uint8_t(values[i]);
        if (m_haveValues && v != m_values[i]) {
            ++m_changes[i];
            m_changedAt[i] = now;
        }
        m_values[i] = v;
    }
    m_haveValues = true;
    applyRows();
}

QVector<int> PinTableModel::visibleRows() const
{
    QVector<int> rows;
    const QString f = m_filter.trimmed();
    for (int i = 0; i < m_pins.size(); ++i) {
        const Pin &p = m_pins[i];
        if (m_device >= 0 && p.dev != m_device)
            continue;
        if (!f.isEmpty() && !p.ball.contains(f, Qt::CaseInsensitive) && !p.port.contains(f, Qt::CaseInsensitive) && !p.net.contains(f, Qt::CaseInsensitive))
            continue;
        if (m_onlyChanged && m_changes[i] == 0)
            continue;
        if (m_onlyDriven && !(m_haveValues && (m_values[i] & 4)))
            continue;
        rows.append(i);
    }
    return rows;
}

// The set of rows changes only with the filters or with "only changed/driven"; otherwise only the cells are redrawn.
void PinTableModel::applyRows()
{
    const QVector<int> rows = visibleRows();
    if (rows != m_rows) {
        beginResetModel();
        m_rows = rows;
        endResetModel();
    } else if (!m_rows.isEmpty()) {
        emit dataChanged(index(0, Level), index(m_rows.size() - 1, Changes));
    }
}

void PinTableModel::setDevice(int dev) { m_device = dev; applyRows(); }
void PinTableModel::setFilter(const QString &text) { m_filter = text; applyRows(); }
void PinTableModel::setOnlyChanged(bool on) { m_onlyChanged = on; applyRows(); }
void PinTableModel::setOnlyDriven(bool on) { m_onlyDriven = on; applyRows(); }

void PinTableModel::resetCounters()
{
    m_changes.fill(0, m_pins.size());
    m_changedAt.fill(-1000000, m_pins.size());
    applyRows();
    if (!m_rows.isEmpty())
        emit dataChanged(index(0, Level), index(m_rows.size() - 1, Changes));
}

void PinTableModel::refreshRecent()
{
    const qint64 now = m_clock.elapsed();
    bool any = false;
    for (qint64 t : std::as_const(m_changedAt))
        if (now - t < kHighlightMs + 400) {
            any = true;
            break;
        }
    if (any && !m_rows.isEmpty())
        emit dataChanged(index(0, Level), index(m_rows.size() - 1, Changes), {Qt::BackgroundRole});
}

QString PinTableModel::levelText(int pin) const
{
    if (!m_haveValues)
        return QStringLiteral("—");
    const int level = m_values[pin] & 3;
    return level == 2 ? QStringLiteral("?") : QString::number(level);
}

QString PinTableModel::modeText(int pin) const
{
    if (!m_haveValues)
        return QString();
    if (m_values[pin] & 4)
        return tr("out");
    return (m_values[pin] & 3) == 2 ? QStringLiteral("—") : tr("in");
}

int PinTableModel::rowCount(const QModelIndex &parent) const { return parent.isValid() ? 0 : int(m_rows.size()); }
int PinTableModel::columnCount(const QModelIndex &parent) const { return parent.isValid() ? 0 : ColumnCount; }

QVariant PinTableModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const int pin = m_rows[index.row()];
    switch (role) {
    case Qt::DisplayRole:
        switch (index.column()) {
        case Ball: return m_pins[pin].ball;
        case Net: return m_pins[pin].net;
        case Port: return m_pins[pin].port;
        case Level: return levelText(pin);
        case Mode: return modeText(pin);
        case Changes: return m_changes[pin] > 0 ? QVariant(m_changes[pin]) : QVariant(QString());
        }
        break;
    case Qt::TextAlignmentRole:
        return index.column() >= Level ? QVariant(int(Qt::AlignCenter)) : QVariant(int(Qt::AlignVCenter | Qt::AlignLeft));
    case Qt::BackgroundRole:
        if (m_clock.elapsed() - m_changedAt[pin] < kHighlightMs)
            return QBrush(QColor(255, 193, 7, 140));
        if (m_haveValues && index.column() == Level && (m_values[pin] & 3) == 1)
            return QBrush(QColor(76, 175, 80, 90));
        break;
    }
    return {};
}

QVariant PinTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole)
        return {};
    switch (section) {
    case Ball: return tr("Ball");
    case Net: return tr("Net");
    case Port: return tr("Pin");
    case Level: return tr("Level");
    case Mode: return tr("Mode");
    case Changes: return tr("Changes");
    }
    return {};
}

QString PinTableModel::toCsv() const
{
    QString out = QStringLiteral("ball,net,pin,level,mode,changes\n");
    for (int pin : m_rows)
        out += QStringLiteral("%1,%2,%3,%4,%5,%6\n").arg(m_pins[pin].ball, m_pins[pin].net, m_pins[pin].port, levelText(pin), modeText(pin)).arg(m_changes[pin]);
    return out;
}
