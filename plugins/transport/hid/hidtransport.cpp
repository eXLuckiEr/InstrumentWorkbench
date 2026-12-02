#include "hidtransport.h"

#include <QStringList>
#include <cstring>

namespace {
constexpr int kPollMs = 5;            // the device answers within 1 ms; reports wait in the queue of hidapi meanwhile
constexpr int kMaxReadsPerPoll = 64;  // not to starve the thread when the device floods us
constexpr int kBufferSize = 1024;

// Keyboards, mice and touch pads are of no interest and fill the list.
bool interesting(const hidapi::DeviceInfo &d) { return d.usagePage != 0x01 && d.usagePage != 0x0D; }
} // namespace

bool HidTransport::parseDevice(const QString &text, quint16 *vid, quint16 *pid, QString *serial)
{
    const QStringList parts = text.trimmed().split(QLatin1Char(':'));
    if (parts.size() < 2)
        return false;
    bool okVid = false, okPid = false;
    const uint v = parts[0].trimmed().toUInt(&okVid, 16);
    const uint p = parts[1].trimmed().toUInt(&okPid, 16);
    if (!okVid || !okPid || v > 0xFFFF || p > 0xFFFF)
        return false;
    *vid = static_cast<quint16>(v);
    *pid = static_cast<quint16>(p);
    if (serial)
        *serial = parts.size() > 2 ? parts.mid(2).join(QLatin1Char(':')) : QString();
    return true;
}

QString HidTransport::availableText()
{
    QStringList names;
    for (const hidapi::DeviceInfo &d : hidapi::Library::instance().list()) {
        if (interesting(d))
            names << d.text();
        if (names.size() >= 10)
            break;
    }
    return names.isEmpty() ? tr("none found") : names.join(QStringLiteral(", "));
}

void HidTransport::doOpen(const QVariantMap &config)
{
    release();

    QString error;
    hidapi::Library &lib = hidapi::Library::instance();
    if (!lib.load(&error)) {
        fail(error);
        return;
    }

    m_reportSize = qBound(1, config.value("reportSize", 64).toInt(), 1023);
    m_lengthFraming = config.value("reportFormat", "raw").toString().toLower() == QLatin1String("len");

    QString path = config.value("path").toString();
    const QString device = config.value("device").toString();
    if (path.isEmpty()) {
        quint16 vid = 0, pid = 0;
        QString serial;
        if (device.isEmpty() || !parseDevice(device, &vid, &pid, &serial)) {
            fail(tr("The device is not set. Write it as vendor:product in hexadecimal, for example 1a86:e429. "
                    "HID devices: %1").arg(availableText()));
            return;
        }
        for (const hidapi::DeviceInfo &d : lib.list(vid, pid)) {
            if (!serial.isEmpty() && d.serial != serial)
                continue;
            path = d.path;
            break;
        }
        if (path.isEmpty()) {
            fail(tr("No HID device %1 found. HID devices: %2").arg(device, availableText()));
            return;
        }
    }

    m_handle = lib.open(path, &error);
    if (!m_handle) {
        fail(tr("%1 The program that came with the device may hold it: close it. On macOS also look at System Settings > "
                "Privacy & Security > Input Monitoring.").arg(error));
        return;
    }

    if (!m_timer) {
        m_timer = new QTimer(this);
        m_timer->setInterval(kPollMs);
        connect(m_timer, &QTimer::timeout, this, &HidTransport::poll);
    }
    m_timer->start();
    setState(State::Open);
}

void HidTransport::release()
{
    if (m_timer)
        m_timer->stop();
    if (m_handle) {
        hidapi::Library::instance().close(m_handle);
        m_handle = nullptr;
    }
}

void HidTransport::doClose()
{
    release();
}

void HidTransport::poll()
{
    if (!m_handle)
        return;
    hidapi::Library &lib = hidapi::Library::instance();
    unsigned char buf[kBufferSize];
    for (int i = 0; i < kMaxReadsPerPoll; ++i) {
        const int n = lib.read(m_handle, buf, kBufferSize);
        if (n == 0)
            return;
        if (n < 0) {
            const QString why = lib.lastError(m_handle);
            release();
            fail(why.isEmpty() ? tr("The HID device was disconnected.") : tr("The HID device was disconnected: %1").arg(why));
            return;
        }
        if (m_lengthFraming) {
            const int len = qMin<int>(buf[0], n - 1);
            if (len > 0)
                emit dataReceived(QByteArray(reinterpret_cast<const char *>(buf) + 1, len));
        } else {
            emit dataReceived(QByteArray(reinterpret_cast<const char *>(buf), n));
        }
    }
}

qint64 HidTransport::doWrite(const QByteArray &data)
{
    if (!m_handle)
        return -1;
    hidapi::Library &lib = hidapi::Library::instance();
    const int room = m_lengthFraming ? m_reportSize - 1 : m_reportSize;   // data bytes in one report
    if (room < 1)
        return -1;
    qint64 done = 0;
    while (done < data.size()) {
        const int chunk = static_cast<int>(qMin<qint64>(room, data.size() - done));
        QByteArray report(m_reportSize + 1, '\0');    // [0] = report id 0, then the report padded with zeros
        char *out = report.data() + 1;
        if (m_lengthFraming)
            *out++ = static_cast<char>(chunk);
        memcpy(out, data.constData() + done, static_cast<size_t>(chunk));
        if (lib.write(m_handle, reinterpret_cast<const unsigned char *>(report.constData()), report.size()) < 0)
            return done > 0 ? done : -1;
        done += chunk;
    }
    return done;
}
