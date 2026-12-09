#pragma once
#include <QWidget>

#include "iwp/devicemodel.h"
#include "modbussettings.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QSpinBox;
class QTableWidget;
class QTableWidgetItem;

// The register map as a table (edit it, Import / Export as JSON), the live values, a field to write each register,
// the write mode (always starts read-only and is shown loudly when it is not), raw read / write, and the journal.
// The page keeps the map in ModbusSettings (QSettings) and tells the session to "reload" it after "Apply".
class ModbusPage : public QWidget
{
    Q_OBJECT
public:
    explicit ModbusPage(iwp::DeviceModel *model, QWidget *parent = nullptr);

private:
    enum Column { cName, cArea, cAddress, cFormat, cScale, cOffset, cUnit, cWritable, cMin, cMax, cValue, cSet, cCount };

    void fill(const ModbusSettings &s);
    bool read(ModbusSettings &s, QString *error) const;   // the table and the fields -> settings
    void addRow(const modbusmap::RegisterDef &d);
    void apply();
    void importMap();
    void exportMap();
    int rowOf(const QString &name) const;
    void showValue(const QString &key);
    void showMode(int mode);
    void showStatus();
    void tableEdited(QTableWidgetItem *item);
    void rawRead();
    void rawWrite();
    bool rawArgs(QVariantMap &out) const;

    iwp::DeviceModel *m_model;
    QTableWidget *m_table;
    QComboBox *m_mode;
    QLabel *m_banner, *m_status;
    QSpinBox *m_unit, *m_period, *m_gap;
    QComboBox *m_wordOrder;
    QCheckBox *m_byteSwap, *m_traditional, *m_verbose;
    QComboBox *m_rawArea;
    QLineEdit *m_rawAddress, *m_rawValues;
    QPlainTextEdit *m_log;
    bool m_filling = false;
    bool m_traditionalShown = false;   // the form of the addresses in the table now
};
