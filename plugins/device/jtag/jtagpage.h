#pragma once
#include <QWidget>
#include <memory>

#include "iwp/devicemodel.h"

namespace Ui { class JtagPage; }   // generated from jtagpage.ui (Qt Designer)
class PinTableModel;
class BallMapWidget;
class ControlTableModel;

// The devices of the JTAG chain (found by IDCODE, with their BSDL files) and a table of the pins of the chosen
// device: level, direction, how many times the pin changed. The layout is drawn in jtagpage.ui.
class JtagPage : public QWidget
{
    Q_OBJECT
public:
    JtagPage(iwp::DeviceModel *model, QWidget *parent = nullptr);
    ~JtagPage() override;

private:
    void showStatus();
    void showDevices();
    void showPins();
    void showBalls();
    void showControl();
    void showPlan();
    void enterControl();
    void applyControl();
    void updateControlButtons();
    int selectedDevice() const;
    void showValues();
    void showDiag();
    void apply();
    void exportCsv();
    void chooseNets(const QString &key);
    void setNets(const QString &key, const QStringList &files);

    iwp::DeviceModel *m_model;
    std::unique_ptr<Ui::JtagPage> ui;
    PinTableModel *m_pins;
    BallMapWidget *m_map;
    ControlTableModel *m_control;
    bool m_ctlActive = false;    // EXTEST is on (what the session says)
    int m_ctlDev = -1;
    int m_token = 0;             // the number of the last plan that was asked for
};
