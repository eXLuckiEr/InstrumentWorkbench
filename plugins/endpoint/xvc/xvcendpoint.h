#pragma once
#include <memory>

#include "iwp/jtagendpoint.h"
#include "xvc.h"

class QTcpSocket;

// A JTAG cable behind an XVC server. Opening: connect, "getinfo:" (the longest vector the server takes),
// "settck:" (the clock). The calls block the thread of the session, which is meant to be that way.
class XvcEndpoint : public iwp::JtagEndpoint, private jtag::IXvcLink
{
    Q_OBJECT
public:
    explicit XvcEndpoint(QObject *parent = nullptr);
    ~XvcEndpoint() override;
    QString cableInfo() const override { return m_info; }

protected:
    void doOpen(const QVariantMap &config) override;
    void doClose() override;
    bool doShift(const std::vector<uint8_t> &tms, const std::vector<uint8_t> &tdi, std::vector<uint8_t> &tdo,
                 QString *error) override;

private:
    bool exchange(const std::vector<uint8_t> &request, size_t replyBytes, std::vector<uint8_t> &reply, std::string &err) override;
    bool readExactly(char *buffer, qint64 size, int timeoutMs);

    QTcpSocket *m_socket = nullptr;
    std::unique_ptr<jtag::XvcAdapter> m_adapter;
    QString m_info;
};
