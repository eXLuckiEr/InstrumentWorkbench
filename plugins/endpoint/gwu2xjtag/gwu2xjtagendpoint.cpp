#include "gwu2xjtagendpoint.h"

#include <QElapsedTimer>

namespace {
constexpr int kReadTimeoutMs = 3000;
constexpr int kStatusTimeoutMs = 200;
constexpr int kStatusGiveUp = 3;
}

Gwu2xJtagEndpoint::Gwu2xJtagEndpoint(QObject *parent) : iwp::JtagEndpoint(parent) {}

Gwu2xJtagEndpoint::~Gwu2xJtagEndpoint()
{
    doClose();
}

void Gwu2xJtagEndpoint::doOpen(const QVariantMap &config)
{
    usb::Library &lib = usb::Library::instance();
    doClose();

    QString error;
    const QList<usb::DeviceInfo> found = lib.list(jtag::gwu2x::kVid, &error);
    if (!error.isEmpty()) {
        fail(error);
        return;
    }
    const QString wanted = config.value("device").toString().trimmed();   // "bus-port.port", empty: the first one
    usb::DeviceInfo chosen;
    bool have = false;
    for (const usb::DeviceInfo &d : found) {
        if (d.pid != jtag::gwu2x::kPid)
            continue;
        if (wanted.isEmpty() || d.path == wanted) {
            chosen = d;
            have = true;
            break;
        }
    }
    if (!have) {
        QStringList seen;
        for (const usb::DeviceInfo &d : found)
            seen << d.text();
        fail(wanted.isEmpty() ? tr("No Gowin GWU2X found (USB id 33aa:0120). Other Gowin USB devices: %1")
                                    .arg(seen.isEmpty() ? tr("none") : seen.join(QStringLiteral("; ")))
                              : tr("The Gowin GWU2X %1 is not connected").arg(wanted));
        return;
    }
    const int khz = qBound(int(jtag::gwu2x::kMinHz / 1000.0) + 1, config.value("tckKhz", 6000).toInt(), int(jtag::gwu2x::kMaxHz / 1000.0));

    m_handle = lib.open(chosen, &error);
    if (!m_handle) {
        fail(error);
        return;
    }
    m_statusMisses = 0;
    m_adapter = std::make_unique<jtag::gwu2x::Gwu2xAdapter>(static_cast<jtag::gwu2x::IGwu2xPipe &>(*this));
    std::string err;
    double hz = 0;
    if (!m_adapter->init(khz * 1000.0, &hz, err)) {
        doClose();
        fail(QString::fromStdString(err));
        return;
    }
    m_info = tr("Gowin GWU2X [%1], TCK %2 kHz").arg(chosen.path).arg(hz / 1000.0, 0, 'f', 0);
    setState(State::Online);
}

void Gwu2xJtagEndpoint::doClose()
{
    m_adapter.reset();
    if (m_handle) {
        usb::Library::instance().close(m_handle);
        m_handle = nullptr;
    }
}

bool Gwu2xJtagEndpoint::doShift(const std::vector<uint8_t> &tms, const std::vector<uint8_t> &tdi, std::vector<uint8_t> &tdo, QString *error)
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
    fail(QString::fromStdString(err));
    return false;
}

bool Gwu2xJtagEndpoint::write(const uint8_t *data, size_t size, std::string &err)
{
    QString e;
    if (usb::Library::instance().bulkWrite(m_handle, jtag::gwu2x::kEpOut, data, int(size), 1000, &e))
        return true;
    err = e.toStdString();
    return false;
}

// The cable puts a word on endpoint 0x83 when it is asked to send data back, and openFPGALoader takes it away before
// reading. Nothing is known about what the word says, so a missing one is not an error; after a few misses in a row
// the cable is not asked any more (each miss costs the timeout).
void Gwu2xJtagEndpoint::drainStatus()
{
    if (m_statusMisses >= kStatusGiveUp)
        return;
    uint8_t packet[64];
    int got = 0;
    QString ignore;
    usb::Library::instance().bulkRead(m_handle, jtag::gwu2x::kEpStatus, packet, int(sizeof packet), kStatusTimeoutMs, &got, &ignore);
    m_statusMisses = got > 0 ? 0 : m_statusMisses + 1;
}

bool Gwu2xJtagEndpoint::read(uint8_t *data, size_t size, std::string &err)
{
    QElapsedTimer clock;
    clock.start();
    size_t have = 0;
    uint8_t packet[512];   // a transfer brings up to one USB packet (64 bytes at full speed)
    while (have < size) {
        int got = 0;
        QString e;
        if (!usb::Library::instance().bulkRead(m_handle, jtag::gwu2x::kEpIn, packet, int(sizeof packet), 200, &got, &e)) {
            err = e.toStdString();
            return false;
        }
        if (got > 0) {
            if (have + size_t(got) > size) {
                err = "the cable returned more bytes than were asked for";
                return false;
            }
            std::copy(packet, packet + got, data + have);
            have += size_t(got);
        } else if (clock.elapsed() > kReadTimeoutMs) {
            err = "the cable did not answer (timeout)";
            return false;
        }
    }
    return true;
}
