#pragma once
#include <cstdint>
#include <vector>

#include "iwp/endpoint.h"
#include "iwp/global.h"

namespace iwp {

// A JTAG cable (FTDI MPSSE, XVC over TCP...) as an endpoint of kind "jtag". JTAG is not request/response text,
// so a cable plugin derives from this class and a device session calls shift() directly (they live in the same
// thread, so the call simply blocks that thread until the cable is done).
class IWP_SDK_EXPORT JtagEndpoint : public IEndpoint
{
    Q_OBJECT
public:
    explicit JtagEndpoint(QObject *parent = nullptr);
    ~JtagEndpoint() override;

    QString kind() const override { return QStringLiteral("jtag"); }

    // Clocks TCK once for every element: TMS[i] and TDI[i] are applied, tdo[i] is the level of TDO before the rising
    // edge of that clock. The three vectors have the same length, one bit per element (0 or 1).
    // False (and `error`) when the cable is not online or failed.
    bool shift(const std::vector<uint8_t> &tms, const std::vector<uint8_t> &tdi, std::vector<uint8_t> &tdo,
               QString *error = nullptr);
    // One line about the cable for the user ("FT232H, 6 MHz").
    virtual QString cableInfo() const { return {}; }

protected:
    virtual bool doShift(const std::vector<uint8_t> &tms, const std::vector<uint8_t> &tdi, std::vector<uint8_t> &tdo,
                         QString *error) = 0;
    void doSend(quint64 id, const Request &request) final;
};

} // namespace iwp
