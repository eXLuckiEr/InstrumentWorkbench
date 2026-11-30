#pragma once
#include <QStringList>
#include <QTimer>
#include <map>
#include <memory>
#include <vector>

#include "iwp/jtagendpoint.h"
#include "iwp/session.h"
#include "jtagchain.h"
#include "netnames.h"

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
//   nets_info   QString: how many net names were read from the constraint files (XDC, QSF, LPF) of the devices;
//               pins and balls carry {net}, the entries of "devices" carry {netKey} (the key of the settings)
//   scan_ms     double: the last scan, milliseconds
//   control     QVariantMap {active, dev, name, error}: whether EXTEST is on (the pins are driven by this program)
//   control_plan QVariantMap {token, ok, error, items[{pin, ball, port, before, after, requested}]}: the answer to
//               "control_plan"; "pins" entries also carry {drive}: the pin can be driven
// Commands: reload - read the settings and the folder again and detect the chain again (no reconnect).
//   control_enter   (dev)           EXTEST on for one device, the pins keep the state they have now
//   control_plan    {token, changes[{pin, mode}]}   what would change (mode 1: drive 0, 2: drive 1, 3: high impedance)
//   control_apply   (token)         applies the plan that was answered with this token, nothing else
//   control_release                 EXTEST off: the logic of the device has its pins back
// Nothing is driven unless the user entered the control mode and confirmed the plan (the page asks).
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
    void loadNets(const QMap<QString, QStringList> &files);
    QString netOf(size_t device, const std::string &ball) const;
    void resetModel();
    void poll();
    void note(const QString &line);
    void controlEnter(int dev);
    void controlPlan(const QVariantMap &arg);
    void controlApply(int token);
    void controlRelease(const QString &why = QString());
    void publishControl(const QString &error = QString());

    iwp::JtagEndpoint *m_cable = nullptr;
    QTimer *m_timer;
    jtag::BsdlLibrary m_lib;
    std::vector<std::map<std::string, std::string>> m_nets;   // per device of the chain: ball (upper case) -> name
    std::unique_ptr<CableAdapter> m_adapter;
    std::unique_ptr<jtag::Chain> m_chain;
    std::vector<jtag::ChainDevice> m_devs;
    std::vector<std::vector<jtag::PinDef>> m_defs;   // per device; empty for devices without pins
    QStringList m_diag;
    bool m_usable = false;
    int m_failures = 0;

    // control mode (EXTEST)
    bool m_ctl = false;
    int m_ctlDev = -1;
    jtag::Bits m_image;                        // the boundary register image that is on the pins
    std::vector<std::pair<int, int>> m_pinMap; // number in "pins" -> (device, number in m_defs[device])
    std::vector<int> m_pinBase;                // per device: the number of its first pin in "pins"
    int m_planToken = -1;
    jtag::Bits m_planImage;
};
