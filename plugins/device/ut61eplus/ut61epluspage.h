#pragma once
#include <QHash>
#include <QWidget>

#include "iwp/devicemodel.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QSpinBox;

namespace iwp { class PlotView; }

// The page of the UT61E+: the reading in large digits, what the meter reports about it (mode, range, flags and the
// raw message for working out the unconfirmed fields), and a slow chart recorder.
class Ut61EPlusPage : public QWidget
{
    Q_OBJECT
public:
    Ut61EPlusPage(iwp::DeviceModel *model, QWidget *parent = nullptr);

private:
    void refresh();
    void showStatus(iwp::DeviceModel::Status status, const QString &message);
    void applyWindow();
    void updatePeriodText();

    iwp::DeviceModel *m_model;
    QLabel *m_status;
    QLabel *m_value;
    QLabel *m_info;
    QLabel *m_raw;
    QLabel *m_link;
    QSpinBox *m_period;
    QLabel *m_periodHz;
    iwp::PlotView *m_plot = nullptr;
    QComboBox *m_window = nullptr;
};
