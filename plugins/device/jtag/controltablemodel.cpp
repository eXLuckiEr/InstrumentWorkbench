#include "controltablemodel.h"

#include <QBrush>
#include <QColor>
#include <QComboBox>
#include <QTimer>
#include <QVariantMap>

ControlTableModel::ControlTableModel(QObject *parent) : QAbstractTableModel(parent) {}

QString ControlTableModel::modeText(int mode)
{
    switch (mode) {
    case Drive0: return tr("drive 0");
    case Drive1: return tr("drive 1");
    case HiZ: return tr("Hi-Z (input)");
    default: return tr("— leave —");
    }
}

void ControlTableModel::setPins(const QVariantList &pins)
{
    beginResetModel();
    m_pins.clear();
    m_mode.clear();
    for (int i = 0; i < pins.size(); ++i) {
        const QVariantMap m = pins[i].toMap();
        if (!m.value(QStringLiteral("drive")).toBool())
            continue;
        Pin p;
        p.number = i;
        p.dev = m.value(QStringLiteral("dev")).toInt();
        p.ball = m.value(QStringLiteral("ball")).toString();
        p.net = m.value(QStringLiteral("net")).toString();
        const int index = m.value(QStringLiteral("index"), -1).toInt();
        p.port = m.value(QStringLiteral("port")).toString() + (index >= 0 ? QStringLiteral("(%1)").arg(index) : QString());
        m_pins.append(p);
    }
    m_values.clear();
    rebuild();
    endResetModel();
}

void ControlTableModel::rebuild()
{
    m_rows.clear();
    const QString f = m_filter.trimmed();
    for (int i = 0; i < m_pins.size(); ++i) {
        const Pin &p = m_pins[i];
        if (m_device >= 0 && p.dev != m_device)
            continue;
        if (!f.isEmpty() && !p.ball.contains(f, Qt::CaseInsensitive) && !p.port.contains(f, Qt::CaseInsensitive) && !p.net.contains(f, Qt::CaseInsensitive))
            continue;
        m_rows.append(i);
    }
}

void ControlTableModel::setDevice(int dev)
{
    if (dev == m_device)
        return;
    beginResetModel();
    m_device = dev;
    m_mode.clear();   // wishes of another device do not carry over
    rebuild();
    endResetModel();
}

void ControlTableModel::setFilter(const QString &text)
{
    beginResetModel();
    m_filter = text;
    rebuild();
    endResetModel();
}

void ControlTableModel::setEditable(bool on)
{
    if (on == m_editable)
        return;
    m_editable = on;
    if (!on)
        m_mode.clear();
    if (!m_rows.isEmpty())
        emit dataChanged(index(0, Now), index(m_rows.size() - 1, Set));
}

void ControlTableModel::setValues(const QByteArray &values)
{
    m_values = values;
    if (!m_rows.isEmpty())
        emit dataChanged(index(0, Now), index(m_rows.size() - 1, Now), {Qt::DisplayRole, Qt::BackgroundRole});
}

QVariantList ControlTableModel::changes() const
{
    QVariantList out;
    for (auto it = m_mode.cbegin(); it != m_mode.cend(); ++it) {
        QVariantMap c;
        c[QStringLiteral("pin")] = it.key();
        c[QStringLiteral("mode")] = it.value();
        out.append(c);
    }
    return out;
}

void ControlTableModel::clearChanges()
{
    if (m_mode.isEmpty())
        return;
    m_mode.clear();
    if (!m_rows.isEmpty())
        emit dataChanged(index(0, Set), index(m_rows.size() - 1, Set));
}

int ControlTableModel::rowCount(const QModelIndex &parent) const { return parent.isValid() ? 0 : int(m_rows.size()); }
int ControlTableModel::columnCount(const QModelIndex &parent) const { return parent.isValid() ? 0 : ColumnCount; }

QString ControlTableModel::nowText(int number) const
{
    if (number < 0 || number >= m_values.size())
        return QStringLiteral("—");
    const uint8_t v = uint8_t(m_values[number]);
    const int level = v & 3;
    const QString l = level == 2 ? QStringLiteral("?") : QString::number(level);
    return (v & 4) ? tr("drives %1").arg(l) : tr("input, level %1").arg(l);
}

QVariant ControlTableModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const Pin &p = m_pins[m_rows[index.row()]];
    switch (role) {
    case Qt::DisplayRole:
        switch (index.column()) {
        case Ball: return p.ball;
        case Net: return p.net;
        case Port: return p.port;
        case Now: return nowText(p.number);
        case Set: return modeText(m_mode.value(p.number, Keep));
        }
        break;
    case Qt::EditRole:
        if (index.column() == Set)
            return m_mode.value(p.number, Keep);
        break;
    case Qt::BackgroundRole:
        if (index.column() == Set && m_mode.contains(p.number))
            return QBrush(QColor(255, 193, 7, 150));
        if (index.column() == Now && p.number < m_values.size() && (uint8_t(m_values[p.number]) & 4))
            return QBrush(QColor(255, 109, 0, 80));
        break;
    }
    return {};
}

bool ControlTableModel::setData(const QModelIndex &index, const QVariant &value, int role)
{
    if (!m_editable || role != Qt::EditRole || !index.isValid() || index.column() != Set || index.row() >= m_rows.size())
        return false;
    const int mode = value.toInt();
    if (mode < Keep || mode > HiZ)
        return false;
    const int number = m_pins[m_rows[index.row()]].number;
    if (mode == Keep)
        m_mode.remove(number);
    else
        m_mode.insert(number, mode);
    emit dataChanged(index, index);
    return true;
}

Qt::ItemFlags ControlTableModel::flags(const QModelIndex &index) const
{
    Qt::ItemFlags f = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
    if (index.column() == Set && m_editable)
        f |= Qt::ItemIsEditable;
    return f;
}

QVariant ControlTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole)
        return {};
    switch (section) {
    case Ball: return tr("Ball");
    case Net: return tr("Net");
    case Port: return tr("Pin");
    case Now: return tr("Now");
    case Set: return tr("Set to");
    }
    return {};
}

QWidget *ModeDelegate::createEditor(QWidget *parent, const QStyleOptionViewItem &, const QModelIndex &) const
{
    auto *box = new QComboBox(parent);
    for (int m = ControlTableModel::Keep; m <= ControlTableModel::HiZ; ++m)
        box->addItem(ControlTableModel::modeText(m), m);
    // the choice is taken at once; the list opens when the cell is edited
    connect(box, &QComboBox::activated, this, [this, box] {
        emit const_cast<ModeDelegate *>(this)->commitData(box);
        emit const_cast<ModeDelegate *>(this)->closeEditor(box);
    });
    QTimer::singleShot(0, box, &QComboBox::showPopup);
    return box;
}

void ModeDelegate::setEditorData(QWidget *editor, const QModelIndex &index) const
{
    auto *box = static_cast<QComboBox *>(editor);
    box->setCurrentIndex(box->findData(index.data(Qt::EditRole)));
}

void ModeDelegate::setModelData(QWidget *editor, QAbstractItemModel *model, const QModelIndex &index) const
{
    model->setData(index, static_cast<QComboBox *>(editor)->currentData(), Qt::EditRole);
}
