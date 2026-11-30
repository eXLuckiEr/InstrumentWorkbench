#pragma once
#include <QStringList>
#include <QTimer>
#include <memory>
#include <vector>

#include "iwp/jtagendpoint.h"
#include "iwp/session.h"
#include "jtagchain.h"

// Reads the pins of the devices of a JTAG chain (boundary scan, SAMPLE): nothing is driven, the devices keep
// working. After connecting the chain is detected by IDCODE, the BSDL file of every device is found in the folder
// of the settings, the instruction lengths are checked against the real chain, then the boundary registers are
// read every period.
//
// Model keys:
//   cable       QString: what the cable says about itself
//   devices     QVariantList of {index, idcode, maker, part, name, file, package, irLength, cells, state}; state is
//               "ok" (pins are read), "nopins" (a file without a boundary register: ARM debug port...),
//               "nofile" (no BSDL file for this IDCODE), "bypass" (a device without IDCODE)
//   pins        QVariantList of {dev, port, index, ball}, empty when the chain cannot be read
//   values      QByteArray, one byte per entry of "pins": 0/1 level, 2 unknown; +4 when the device drives the pin
//   diag        QString: what is wrong or doubtful (missing files, a chain that does not add up)
//   bsdl_info   QString: how many files were read from which folder
//   scan_ms     double: the last scan, milliseconds
// Commands: reload - read the settings and the folder again and detect the chain again (no reconnect).
class CableAdapter : public jtag::IAdapter
{
public:
    explicit CableAdapter(iwp::JtagEndpoint *cable) : m_cable(cable) {}
    bool shift(const jtag::Bits &tms, const jtag::Bits &tdi, jtag::Bits &tdo, std::string *error) override;

private:
    iwp::JtagEndpoint *m_cable;
};

class JtagSession : public iwp::SessionBase
{
    Q_OBJECT
public:
    JtagSession(const Endpoints &endpoints, iwp::DeviceModel *model, QObject *parent = nullptr);

protected:
    void onStart() override;
    void onStopped() override;
    void onCommand(const QString &name, const QVariant &arg) override;

private:
    bool connectChain(QString *error);
    void loadLibrary(const QString &dir);
    void resetModel();
    void poll();
    void note(const QString &line);

    iwp::JtagEndpoint *m_cable = nullptr;
    QTimer *m_timer;
    jtag::BsdlLibrary m_lib;
    std::unique_ptr<CableAdapter> m_adapter;
    std::unique_ptr<jtag::Chain> m_chain;
    std::vector<jtag::ChainDevice> m_devs;
    std::vector<std::vector<jtag::PinDef>> m_defs;   // per device; empty for devices without pins
    QStringList m_diag;
    bool m_usable = false;
    int m_failures = 0;
};
