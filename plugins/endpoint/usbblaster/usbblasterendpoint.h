#pragma once
#include <memory>

#include "iwp/jtagendpoint.h"
#include "libusbdyn.h"
#include "usbblaster.h"

// The Intel/Altera USB-Blaster II as a JTAG cable, through libusb. The calls block the thread of the session.
//
// If the cable has no firmware yet (USB id 09fb:6010, what a board shows after power on) the firmware file of the
// settings is loaded into the RAM of its controller first, exactly as Quartus does on every connection, and the cable
// shows up again as 09fb:6810. Without a file nothing is loaded: the user is told what is missing.
class UsbBlasterEndpoint : public iwp::JtagEndpoint, private jtag::blaster::IBlasterPipe
{
    Q_OBJECT
public:
    explicit UsbBlasterEndpoint(QObject *parent = nullptr);
    ~UsbBlasterEndpoint() override;
    QString cableInfo() const override { return m_info; }

protected:
    void doOpen(const QVariantMap &config) override;
    void doClose() override;
    bool doShift(const std::vector<uint8_t> &tms, const std::vector<uint8_t> &tdi, std::vector<uint8_t> &tdo,
                 QString *error) override;

private:
    bool write(const uint8_t *data, size_t size, std::string &err) override;
    bool read(uint8_t *data, size_t size, std::string &err) override;
    bool loadFirmware(const usb::DeviceInfo &cable, const QString &file, QString *error);

    usb::Handle m_handle = nullptr;
    std::unique_ptr<jtag::blaster::BlasterAdapter> m_adapter;
    QString m_info;
    uint8_t m_epOut = 0x04, m_epIn = 0x88;
    QString m_endpoints;
    QString m_revision;   // what the revision request 0x94 showed, for the error text
};
