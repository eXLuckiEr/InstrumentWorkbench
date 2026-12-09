#pragma once
#include <memory>

#include "gwu2x.h"
#include "iwp/jtagendpoint.h"
#include "libusbdyn.h"

// The Gowin GWU2X as a JTAG cable, through libusb. The calls block the thread of the session.
class Gwu2xJtagEndpoint : public iwp::JtagEndpoint, private jtag::gwu2x::IGwu2xPipe
{
    Q_OBJECT
public:
    explicit Gwu2xJtagEndpoint(QObject *parent = nullptr);
    ~Gwu2xJtagEndpoint() override;
    QString cableInfo() const override { return m_info; }

protected:
    void doOpen(const QVariantMap &config) override;
    void doClose() override;
    bool doShift(const std::vector<uint8_t> &tms, const std::vector<uint8_t> &tdi, std::vector<uint8_t> &tdo,
                 QString *error) override;

private:
    bool write(const uint8_t *data, size_t size, std::string &err) override;
    void drainStatus() override;
    bool read(uint8_t *data, size_t size, std::string &err) override;

    usb::Handle m_handle = nullptr;
    std::unique_ptr<jtag::gwu2x::Gwu2xAdapter> m_adapter;
    QString m_info;
    int m_statusMisses = 0;   // how many times in a row the status word did not come: after a few the cable is not asked again
};
