#pragma once
#include <memory>

#include "iwp/jtagendpoint.h"
#include "mpsse.h"

// A JTAG cable on an FTDI MPSSE chip, driven through D2XX. The calls block the thread of the session.
class FtdiJtagEndpoint : public iwp::JtagEndpoint, private jtag::IMpssePipe
{
    Q_OBJECT
public:
    explicit FtdiJtagEndpoint(QObject *parent = nullptr);
    ~FtdiJtagEndpoint() override;
    QString cableInfo() const override { return m_info; }

protected:
    void doOpen(const QVariantMap &config) override;
    void doClose() override;
    bool doShift(const std::vector<uint8_t> &tms, const std::vector<uint8_t> &tdi, std::vector<uint8_t> &tdo,
                 QString *error) override;

private:
    bool write(const uint8_t *data, size_t size, std::string &err) override;
    bool read(uint8_t *data, size_t size, std::string &err) override;

    void *m_handle = nullptr;
    std::unique_ptr<jtag::MpsseAdapter> m_adapter;
    QString m_info;
};
