#pragma once
#include <QWidget>
#include <memory>

#include "iwp/devicemodel.h"

namespace Ui { class JtagPage; }   // generated from jtagpage.ui (Qt Designer)
class PinTableModel;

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
    void showValues();
    void showDiag();
    void apply();
    void exportCsv();

    iwp::DeviceModel *m_model;
    std::unique_ptr<Ui::JtagPage> ui;
    PinTableModel *m_pins;
};
