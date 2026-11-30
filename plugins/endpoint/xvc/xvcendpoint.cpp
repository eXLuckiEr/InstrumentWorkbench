#include "xvcendpoint.h"

#include <QElapsedTimer>
#include <QTcpSocket>

namespace {
constexpr int kConnectTimeoutMs = 4000;
constexpr int kAnswerTimeoutMs = 4000;
}

XvcEndpoint::XvcEndpoint(QObject *parent) : iwp::JtagEndpoint(parent) {}
XvcEndpoint::~XvcEndpoint() = default;

void XvcEndpoint::doOpen(const QVariantMap &config)
{
    if (!m_socket)   // created here, not in the constructor: the endpoint is moved to its thread
        m_socket = new QTcpSocket(this);
    m_socket->abort();
    m_adapter.reset();

    const QString host = config.value("host", "127.0.0.1").toString().trimmed();
    const int port = config.value("port", 2542).toInt();
    const int khz = qMax(1, config.value("tckKhz", 6000).toInt());
    if (host.isEmpty()) {
        fail(tr("The address of the XVC server is not set"));
        return;
    }
    m_socket->connectToHost(host, quint16(port));
    if (!m_socket->waitForConnected(kConnectTimeoutMs)) {
        fail(tr("Cannot connect to %1:%2: %3").arg(host).arg(port).arg(m_socket->errorString()));
        return;
    }
    m_socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);

    // getinfo: -> "xvcServer_v1.0:<bytes>\n"
    m_socket->write("getinfo:");
    QByteArray line;
    QElapsedTimer clock;
    clock.start();
    while (!line.endsWith('\n') && clock.elapsed() < kAnswerTimeoutMs && line.size() < 256) {
        if (m_socket->bytesAvailable() == 0 && !m_socket->waitForReadyRead(200))
            continue;
        char c;
        while (m_socket->bytesAvailable() > 0 && m_socket->read(&c, 1) == 1) {
            line.append(c);
            if (c == '\n')
                break;
        }
    }
    if (!line.startsWith("xvcServer")) {
        m_socket->abort();
        fail(tr("%1:%2 does not answer like an XVC server").arg(host).arg(port));
        return;
    }
    const size_t maxVector = jtag::xvc::parseMaxVector(line.trimmed().toStdString());

    // settck: the period in ns; a server that cannot do it keeps its own clock, which is not an error
    const uint32_t ns = uint32_t(1000000.0 / double(khz));
    const std::vector<uint8_t> set = jtag::xvc::settckRequest(ns);
    m_socket->write(reinterpret_cast<const char *>(set.data()), qint64(set.size()));
    char reply[4];
    uint32_t actualNs = 0;
    if (readExactly(reply, 4, kAnswerTimeoutMs))
        for (int i = 0; i < 4; ++i)
            actualNs |= uint32_t(uint8_t(reply[i])) << (8 * i);

    m_adapter = std::make_unique<jtag::XvcAdapter>(static_cast<jtag::IXvcLink &>(*this), maxVector);
    m_info = tr("XVC %1:%2, %3, up to %4 bytes per request")
                 .arg(host).arg(port)
                 .arg(actualNs > 0 ? tr("TCK %1 kHz").arg(1.0e6 / double(actualNs), 0, 'f', 0) : tr("the clock is set by the server"))
                 .arg(maxVector);
    setState(State::Online);
}

void XvcEndpoint::doClose()
{
    m_adapter.reset();
    if (m_socket)
        m_socket->abort();
}

bool XvcEndpoint::doShift(const std::vector<uint8_t> &tms, const std::vector<uint8_t> &tdi, std::vector<uint8_t> &tdo, QString *error)
{
    if (!m_adapter) {
        if (error)
            *error = tr("The cable is not connected");
        return false;
    }
    std::string err;
    if (m_adapter->shift(tms, tdi, tdo, &err))
        return true;
    if (error)
        *error = QString::fromStdString(err);
    fail(QString::fromStdString(err));   // the link is broken: the session sees the endpoint going down
    return false;
}

bool XvcEndpoint::exchange(const std::vector<uint8_t> &request, size_t replyBytes, std::vector<uint8_t> &reply, std::string &err)
{
    if (!m_socket || m_socket->state() != QAbstractSocket::ConnectedState) {
        err = "the connection to the XVC server is closed";
        return false;
    }
    qint64 sent = 0;
    while (sent < qint64(request.size())) {
        const qint64 n = m_socket->write(reinterpret_cast<const char *>(request.data()) + sent, qint64(request.size()) - sent);
        if (n < 0) {
            err = m_socket->errorString().toStdString();
            return false;
        }
        sent += n;
        if (!m_socket->waitForBytesWritten(kAnswerTimeoutMs)) {
            err = "the XVC server does not take data: " + m_socket->errorString().toStdString();
            return false;
        }
    }
    reply.assign(replyBytes, 0);
    if (!readExactly(reinterpret_cast<char *>(reply.data()), qint64(replyBytes), kAnswerTimeoutMs)) {
        err = "the XVC server did not answer in time: " + m_socket->errorString().toStdString();
        return false;
    }
    return true;
}

bool XvcEndpoint::readExactly(char *buffer, qint64 size, int timeoutMs)
{
    QElapsedTimer clock;
    clock.start();
    qint64 got = 0;
    while (got < size) {
        if (m_socket->bytesAvailable() == 0) {
            const int left = timeoutMs - int(clock.elapsed());
            if (left <= 0 || !m_socket->waitForReadyRead(left))
                return false;
        }
        const qint64 n = m_socket->read(buffer + got, size - got);
        if (n < 0)
            return false;
        got += n;
    }
    return true;
}
