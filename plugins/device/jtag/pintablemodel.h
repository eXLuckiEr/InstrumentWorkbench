#pragma once
#include <QAbstractTableModel>
#include <QByteArray>
#include <QElapsedTimer>
#include <QString>
#include <QVariantList>
#include <QVector>

// The pins of the devices of the chain: ball, port, level, direction, how many times the pin changed.
// Fed by the model keys "pins" (the list, once) and "values" (one byte per pin, often).
class PinTableModel : public QAbstractTableModel
{
    Q_OBJECT
public:
    enum Column { Ball, Net, Port, Level, Mode, Changes, ColumnCount };

    explicit PinTableModel(QObject *parent = nullptr);

    void setPins(const QVariantList &pins);
    void setValues(const QByteArray &values);

    void setDevice(int dev);                 // -1: all
    void setFilter(const QString &text);     // a part of the ball, of the name of the net or of the port
    void setOnlyChanged(bool on);
    void setOnlyDriven(bool on);
    void resetCounters();
    void refreshRecent();                    // the highlight of a pin that has just changed fades with time
    QString toCsv() const;                   // the rows that are shown

    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;

private:
    struct Pin {
        int dev = 0;
        QString port;
        QString ball;
        QString net;     // the name of the net from the constraint files, may be empty
    };
    QVector<int> visibleRows() const;
    void applyRows();
    QString levelText(int pin) const;
    QString modeText(int pin) const;

    QVector<Pin> m_pins;
    QVector<uint8_t> m_values;
    QVector<int> m_changes;
    QVector<qint64> m_changedAt;
    QVector<int> m_rows;     // the pins that are shown
    QElapsedTimer m_clock;
    bool m_haveValues = false;
    int m_device = -1;
    QString m_filter;
    bool m_onlyChanged = false;
    bool m_onlyDriven = false;
};
