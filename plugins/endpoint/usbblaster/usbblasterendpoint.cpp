#include "usbblasterendpoint.h"

#include <QElapsedTimer>
#include <QFile>
#include <QThread>

namespace {
constexpr uint8_t kEpOutDefault = 0x04;    // bulk OUT, used only if the descriptor cannot be read
constexpr uint8_t kEpInDefault = 0x88;     // bulk IN
constexpr uint16_t kCpucs = 0xE600; // the CPU control register of the FX2: bit 0 holds the 8051 in reset
constexpr uint8_t kRequestFirmware = 0xA0;
constexpr int kReadTimeoutMs = 3000;
}

UsbBlasterEndpoint::UsbBlasterEndpoint(QObject *parent) : iwp::JtagEndpoint(parent) {}

UsbBlasterEndpoint::~UsbBlasterEndpoint()
{
    doClose();
}

// RAM download of the FX2: hold the CPU in reset, write the program with vendor requests 0xA0 (the address is the
// value of the request), release the reset. The chip then runs the new program and shows up again on the bus.
// Nothing is written to an EEPROM, the cable is as before after a power cycle.
bool UsbBlasterEndpoint::loadFirmware(const usb::DeviceInfo &cable, const QString &file, QString *error)
{
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly)) {
        *error = tr("The firmware file %1 cannot be opened").arg(file);
        return false;
    }
    std::vector<jtag::blaster::HexSection> sections;
    std::string err;
    if (!jtag::blaster::parseIntelHex(f.readAll().toStdString(), sections, err)
        || !jtag::blaster::hexFitsFx2(sections, err)) {
        *error = tr("The firmware file %1: %2").arg(file, QString::fromStdString(err));
        return false;
    }
    usb::Library &lib = usb::Library::instance();
    usb::Handle h = lib.open(cable, error, false);   // control transfers only: no interface is needed (a cable without firmware may have none)
    if (!h)
        return false;
    const uint8_t hold = 1, run = 0;
    bool ok = lib.vendorOut(h, kRequestFirmware, kCpucs, &hold, 1, error);
    for (const jtag::blaster::HexSection &s : sections) {
        for (size_t at = 0; ok && at < s.data.size(); at += 64) {
            const uint16_t n = uint16_t(std::min<size_t>(64, s.data.size() - at));
            ok = lib.vendorOut(h, kRequestFirmware, uint16_t(s.address + at), s.data.data() + at, n, error);
        }
    }
    if (ok) {
        QString ignore;   // the chip may disconnect while this is answered
        lib.vendorOut(h, kRequestFirmware, kCpucs, &run, 1, &ignore);
    }
    lib.close(h);
    return ok;
}

void UsbBlasterEndpoint::doOpen(const QVariantMap &config)
{
    usb::Library &lib = usb::Library::instance();
    doClose();

    QString error;
    QList<usb::DeviceInfo> found = lib.list(jtag::blaster::kVid, &error);
    if (!error.isEmpty()) {
        fail(error);
        return;
    }
    const QString wanted = config.value("device").toString().trimmed();   // "bus-port.port", empty: the first one
    usb::DeviceInfo chosen;
    bool have = false;
    for (const usb::DeviceInfo &d : found) {
        if (d.pid != jtag::blaster::kPidReady && d.pid != jtag::blaster::kPidUninitialized)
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
        fail(wanted.isEmpty() ? tr("No USB-Blaster II found (USB id 09fb:6010 or 09fb:6810). Other USB devices of Altera: %1")
                                    .arg(seen.isEmpty() ? tr("none") : seen.join(QStringLiteral("; ")))
                              : tr("The USB-Blaster II %1 is not connected").arg(wanted));
        return;
    }

    // A cable can show the "ready" id and still run no firmware (its USB chip then answers with the descriptors of
    // its ROM and nobody takes the data). The firmware answers the revision request 0x94, so that decides.
    const QString file = config.value("firmware").toString().trimmed();
    m_revision.clear();
    bool revisionOk = true;
    if (chosen.pid == jtag::blaster::kPidReady) {
        revisionOk = false;
        usb::Handle probe = lib.open(chosen, nullptr, false);
        if (probe) {
            uint8_t rev[5] = {};
            revisionOk = lib.vendorIn(probe, 0x94, rev, sizeof rev);
            lib.close(probe);
        }
        m_revision = revisionOk ? QStringLiteral("firmware answers") : QStringLiteral("firmware does not answer request 0x94");
    }
    if (chosen.pid == jtag::blaster::kPidUninitialized || (!revisionOk && !file.isEmpty())) {
        if (file.isEmpty()) {
            fail(tr("The USB-Blaster II (%1) has no firmware yet. Choose the file blaster_6810.hex of Quartus in the settings of the cable: "
                    "it is loaded into the RAM of the cable only, as Quartus does on every connection. Nothing was loaded.")
                     .arg(chosen.text()));
            return;
        }
        if (!loadFirmware(chosen, file, &error)) {
            fail(error);
            return;
        }
        // The cable disconnects and comes back with the new firmware. It may come back with another USB id (the
        // firmware has its own descriptors), so any Altera cable at the same place on the bus counts.
        QThread::msleep(2000);   // let it disconnect first, the old device must not be taken for the new one
        bool ready = false;
        QStringList seen;
        for (int attempt = 0; attempt < 13 && !ready; ++attempt) {
            if (attempt > 0)
                QThread::msleep(1000);
            seen.clear();
            for (const usb::DeviceInfo &d : lib.list(jtag::blaster::kVid, nullptr)) {
                seen << d.text();
                if (d.path == chosen.path) {
                    chosen = d;
                    ready = true;
                    break;
                }
            }
        }
        m_revision = QStringLiteral("firmware loaded by this program, the cable came back as %1").arg(chosen.text());
        if (!ready) {
            fail(tr("The firmware was loaded, but the cable did not come back at the same place (%1) in 15 s. Altera devices now: %2. "
                    "Unplug the cable and try again.")
                     .arg(chosen.path, seen.isEmpty() ? tr("none") : seen.join(QStringLiteral("; "))));
            return;
        }
    }

    m_handle = lib.open(chosen, &error);
    if (!m_handle) {
        fail(error);
        return;
    }
    // The JTAG pipe is OUT 0x04 / IN 0x88, as in OpenOCD. Which alternate setting of the interface carries them
    // differs from cable to cable, so the settings that have them are tried in turn until a write goes through.
    QList<uint8_t> alts;
    m_endpoints.clear();
    lib.bulkEndpoints(m_handle, &alts, &m_endpoints);
    m_epOut = kEpOutDefault;
    m_epIn = kEpInDefault;
    uint8_t rev[5] = {};
    lib.vendorIn(m_handle, 0x94, rev, sizeof rev);   // firmware revision; OpenOCD reads it before the first transfer
    if (!alts.contains(0))
        alts.prepend(0);   // OpenOCD uses the setting the cable starts in, so that one is tried first
    std::string err;
    bool ok = false;
    int used = 0;
    for (const uint8_t alt : alts) {
        QString altError;
        if (alt != 0 && !lib.setAlt(m_handle, alt, &altError)) {
            err = altError.toStdString();
            continue;
        }
        lib.clearHalt(m_handle, m_epOut);
        lib.clearHalt(m_handle, m_epIn);
        m_adapter = std::make_unique<jtag::blaster::BlasterAdapter>(static_cast<jtag::blaster::IBlasterPipe &>(*this), true);
        if (m_adapter->init(err)) {
            ok = true;
            used = alt;
            break;
        }
        m_adapter.reset();
    }
    if (!ok) {
        doClose();
        fail(QString::fromStdString(err));
        return;
    }
    m_info = tr("USB-Blaster II [%1], interface setting %2").arg(chosen.path).arg(used);
    setState(State::Online);
}

void UsbBlasterEndpoint::doClose()
{
    if (m_adapter && m_handle) {
        std::string ignore;
        m_adapter->release(ignore);
    }
    m_adapter.reset();
    if (m_handle) {
        usb::Library::instance().close(m_handle);
        m_handle = nullptr;
    }
}

bool UsbBlasterEndpoint::doShift(const std::vector<uint8_t> &tms, const std::vector<uint8_t> &tdi, std::vector<uint8_t> &tdo, QString *error)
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

bool UsbBlasterEndpoint::write(const uint8_t *data, size_t size, std::string &err)
{
    QString e;
    if (usb::Library::instance().bulkWrite(m_handle, m_epOut, data, int(size), 1000, &e))
        return true;
    err = (e + QStringLiteral(" (OUT 0x%1; %3; bulk: %2)").arg(int(m_epOut), 2, 16, QLatin1Char('0')).arg(m_endpoints.isEmpty() ? QStringLiteral("unreadable") : m_endpoints, m_revision)).toStdString();
    return false;
}

bool UsbBlasterEndpoint::read(uint8_t *data, size_t size, std::string &err)
{
    QElapsedTimer clock;
    clock.start();
    size_t have = 0;
    uint8_t packet[512];   // a transfer brings up to one USB packet (64 bytes at full speed, 512 at high speed)
    while (have < size) {
        int got = 0;
        QString e;
        if (!usb::Library::instance().bulkRead(m_handle, m_epIn, packet, int(sizeof packet), 200, &got, &e)) {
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
