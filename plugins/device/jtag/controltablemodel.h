#pragma once
#include <QAbstractTableModel>
#include <QByteArray>
#include <QHash>
#include <QStyledItemDelegate>
#include <QVariantList>
#include <QVector>

// The pins of one device that can be driven (EXTEST), with what they do now and what the user wants them to do.
// The wishes are only collected here; nothing reaches the chain until the page has shown the plan and the user
// confirmed it.
class ControlTableModel : public QAbstractTableModel
{
    Q_OBJECT
public:
    enum Column { Ball, Net, Port, Now, Set, ColumnCount };
    enum Mode { Keep = 0, Drive0 = 1, Drive1 = 2, HiZ = 3 };

    explicit ControlTableModel(QObject *parent = nullptr);

    void setPins(const QVariantList &pins);     // the model key "pins": only {drive: true} entries are kept
    void setValues(const QByteArray &values);   // the model key "values"
    void setDevice(int dev);
    void setFilter(const QString &text);
    void setEditable(bool on);                  // the wishes can be entered only while the control mode is on
    int changeCount() const { return int(m_mode.size()); }
    QVariantList changes() const;               // [{pin, mode}] in the form of the session command
    void clearChanges();

    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    bool setData(const QModelIndex &index, const QVariant &value, int role) override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;

    static QString modeText(int mode);

private:
    struct Pin {
        int number = 0;     // the place in the list "pins" (and in the values)
        int dev = 0;
        QString ball;
        QString net;
        QString port;
    };
    void rebuild();
    QString nowText(int number) const;

    QVector<Pin> m_pins;
    QByteArray m_values;
    QHash<int, int> m_mode;   // pin number -> wish (Drive0, Drive1, HiZ)
    QVector<int> m_rows;
    int m_device = -1;
    QString m_filter;
    bool m_editable = false;
};

// A drop-down list for the "Set" column.
class ModeDelegate : public QStyledItemDelegate
{
    Q_OBJECT
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &, const QModelIndex &) const override;
    void setEditorData(QWidget *editor, const QModelIndex &index) const override;
    void setModelData(QWidget *editor, QAbstractItemModel *model, const QModelIndex &index) const override;
};
