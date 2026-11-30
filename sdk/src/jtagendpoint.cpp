#include "iwp/jtagendpoint.h"

namespace iwp {

JtagEndpoint::JtagEndpoint(QObject *parent) : IEndpoint(parent) {}
JtagEndpoint::~JtagEndpoint() = default;

bool JtagEndpoint::shift(const std::vector<uint8_t> &tms, const std::vector<uint8_t> &tdi, std::vector<uint8_t> &tdo,
                         QString *error)
{
    if (state() != State::Online) {
        if (error)
            *error = tr("The JTAG cable is not connected");
        return false;
    }
    return doShift(tms, tdi, tdo, error);
}

void JtagEndpoint::doSend(quint64 id, const Request &)
{
    Response r;
    r.error = tr("A JTAG cable takes shift() calls, not requests");
    finish(id, r);
}

} // namespace iwp
