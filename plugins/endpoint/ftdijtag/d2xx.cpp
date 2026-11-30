#include "d2xx.h"

#include <QCoreApplication>
#include <QLibrary>
#include <QObject>
#include <QThread>

namespace d2xx {

#ifdef Q_OS_WIN
#define D2XX_CALL __stdcall
#else
#define D2XX_CALL
#endif

// FT_STATUS, DWORD and ULONG are 32 bit on every platform D2XX exists for.
using FnCreateList = uint32_t(D2XX_CALL *)(uint32_t *);
using FnGetDetail = uint32_t(D2XX_CALL *)(uint32_t, uint32_t *, uint32_t *, uint32_t *, uint32_t *, void *, void *, Handle *);
using FnOpen = uint32_t(D2XX_CALL *)(int, Handle *);
using FnH = uint32_t(D2XX_CALL *)(Handle);
using FnPurge = uint32_t(D2XX_CALL *)(Handle, uint32_t);
using FnUsb = uint32_t(D2XX_CALL *)(Handle, uint32_t, uint32_t);
using FnChars = uint32_t(D2XX_CALL *)(Handle, uint8_t, uint8_t, uint8_t, uint8_t);
using FnLatency = uint32_t(D2XX_CALL *)(Handle, uint8_t);
using FnFlow = uint32_t(D2XX_CALL *)(Handle, uint16_t, uint8_t, uint8_t);
using FnBitMode = uint32_t(D2XX_CALL *)(Handle, uint8_t, uint8_t);
using FnIo = uint32_t(D2XX_CALL *)(Handle, void *, uint32_t, uint32_t *);

namespace {
FnCreateList pCreateList; FnGetDetail pGetDetail; FnOpen pOpen; FnH pClose, pReset; FnPurge pPurge;
FnUsb pUsb, pTimeouts; FnChars pChars; FnLatency pLatency; FnFlow pFlow; FnBitMode pBitMode; FnIo pWrite, pRead;
constexpr uint32_t kReadTimeoutMs = 3000;
}

QString DeviceInfo::text() const
{
    return QStringLiteral("%1  [%2]%3").arg(description.isEmpty() ? QObject::tr("FTDI device") : description, serial,
                                             mpsse() ? QString()
                                             : mpssePossible() ? QObject::tr("  (chip type %1, MPSSE is tried)").arg(type)
                                                               : QObject::tr("  (chip type %1, no MPSSE)").arg(type));
}

Library &Library::instance()
{
    static Library lib;
    return lib;
}

bool Library::load(QString *error)
{
    if (!m_tried) {
        m_tried = true;
        m_lib = new QLibrary;
        // Where to look: the file named by IWP_FTD2XX_LIB, then the folder of the application, then the
        // system's usual search (PATH on Windows, /usr/local/lib and ~/lib on macOS and Linux), then Homebrew.
        QStringList names;
        const QString custom = qEnvironmentVariable("IWP_FTD2XX_LIB");
        if (!custom.isEmpty())
            names << custom;
        const QString appDir = QCoreApplication::applicationDirPath();
#if defined(Q_OS_WIN)
        names << appDir + QStringLiteral("/ftd2xx.dll") << appDir + QStringLiteral("/ftd2xx64.dll");
#elif defined(Q_OS_MACOS)
        names << appDir + QStringLiteral("/libftd2xx.dylib") << QStringLiteral("/opt/homebrew/lib/libftd2xx.dylib");
#else
        names << appDir + QStringLiteral("/libftd2xx.so");
#endif
        names << QStringLiteral("ftd2xx") << QStringLiteral("ftd2xx64");
        for (const QString &n : names) {
            m_lib->setFileName(n);
            if (m_lib->load())
                break;
        }
        if (!m_lib->isLoaded()) {
            m_loadError = QObject::tr("The FTDI D2XX library (ftd2xx) was not found. On Windows it comes with the FTDI driver "
                                      "(install the CDM driver of FTDI or Digilent Adept); on Linux and macOS download "
                                      "libftd2xx from ftdichip.com. A library in another place can be named by the "
                                      "environment variable IWP_FTD2XX_LIB (the full path of the file).");
        } else {
            pCreateList = reinterpret_cast<FnCreateList>(m_lib->resolve("FT_CreateDeviceInfoList"));
            pGetDetail = reinterpret_cast<FnGetDetail>(m_lib->resolve("FT_GetDeviceInfoDetail"));
            pOpen = reinterpret_cast<FnOpen>(m_lib->resolve("FT_Open"));
            pClose = reinterpret_cast<FnH>(m_lib->resolve("FT_Close"));
            pReset = reinterpret_cast<FnH>(m_lib->resolve("FT_ResetDevice"));
            pPurge = reinterpret_cast<FnPurge>(m_lib->resolve("FT_Purge"));
            pUsb = reinterpret_cast<FnUsb>(m_lib->resolve("FT_SetUSBParameters"));
            pTimeouts = reinterpret_cast<FnUsb>(m_lib->resolve("FT_SetTimeouts"));
            pChars = reinterpret_cast<FnChars>(m_lib->resolve("FT_SetChars"));
            pLatency = reinterpret_cast<FnLatency>(m_lib->resolve("FT_SetLatencyTimer"));
            pFlow = reinterpret_cast<FnFlow>(m_lib->resolve("FT_SetFlowControl"));
            pBitMode = reinterpret_cast<FnBitMode>(m_lib->resolve("FT_SetBitMode"));
            pWrite = reinterpret_cast<FnIo>(m_lib->resolve("FT_Write"));
            pRead = reinterpret_cast<FnIo>(m_lib->resolve("FT_Read"));
            if (!pCreateList || !pGetDetail || !pOpen || !pClose || !pReset || !pPurge || !pUsb || !pTimeouts || !pChars
                || !pLatency || !pFlow || !pBitMode || !pWrite || !pRead)
                m_loadError = QObject::tr("The FTDI D2XX library was found, but it is incomplete (%1)").arg(m_lib->fileName());
        }
    }
    if (!m_loadError.isEmpty()) {
        if (error)
            *error = m_loadError;
        return false;
    }
    return true;
}

bool Library::ok(uint32_t status, const char *what, QString *error) const
{
    if (status == 0)
        return true;
    if (error)
        *error = QObject::tr("FTDI: %1 failed (status %2)").arg(QString::fromLatin1(what)).arg(status);
    return false;
}

QList<DeviceInfo> Library::devices(QString *error)
{
    QList<DeviceInfo> out;
    if (!load(error))
        return out;
    uint32_t count = 0;
    if (!ok(pCreateList(&count), "FT_CreateDeviceInfoList", error))
        return out;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t flags = 0, type = 0, id = 0, loc = 0;
        char serial[64] = {0}, desc[128] = {0};
        Handle h = nullptr;
        if (pGetDetail(i, &flags, &type, &id, &loc, serial, desc, &h) != 0)
            continue;
        DeviceInfo d;
        d.index = int(i);
        d.type = type;
        d.serial = QString::fromLatin1(serial);
        d.description = QString::fromLatin1(desc);
        d.inUse = (flags & 1u) != 0;
        out.append(d);
    }
    return out;
}

Handle Library::open(int index, QString *error)
{
    if (!load(error))
        return nullptr;
    Handle h = nullptr;
    const uint32_t st = pOpen(index, &h);
    if (st != 0 || !h) {
        if (error)
            *error = QObject::tr("Cannot open the FTDI device (status %1). Is another program (Vivado, Quartus, Adept) using it?").arg(st);
        return nullptr;
    }
    return h;
}

void Library::close(Handle h)
{
    if (h && pClose)
        pClose(h);
}

void Library::purge(Handle h)
{
    if (h && pPurge)
        pPurge(h, 3);   // FT_PURGE_RX | FT_PURGE_TX
}

bool Library::setupMpsse(Handle h, QString *error)
{
    if (!ok(pReset(h), "FT_ResetDevice", error) || !ok(pPurge(h, 3), "FT_Purge", error)
        || !ok(pUsb(h, 65536, 65536), "FT_SetUSBParameters", error) || !ok(pChars(h, 0, 0, 0, 0), "FT_SetChars", error)
        || !ok(pTimeouts(h, kReadTimeoutMs, kReadTimeoutMs), "FT_SetTimeouts", error)
        || !ok(pLatency(h, 1), "FT_SetLatencyTimer", error) || !ok(pFlow(h, 0x0100, 0, 0), "FT_SetFlowControl", error)
        || !ok(pBitMode(h, 0x00, 0x00), "FT_SetBitMode(reset)", error))
        return false;
    QThread::msleep(20);
    if (!ok(pBitMode(h, 0x00, 0x02), "FT_SetBitMode(MPSSE)", error))
        return false;
    QThread::msleep(50);
    pPurge(h, 3);
    return true;
}

bool Library::write(Handle h, const uint8_t *data, size_t size, QString *error)
{
    size_t done = 0;
    while (done < size) {
        uint32_t n = 0;
        if (!ok(pWrite(h, const_cast<uint8_t *>(data) + done, uint32_t(size - done), &n), "FT_Write", error))
            return false;
        if (n == 0) {
            if (error)
                *error = QObject::tr("FTDI: the chip does not take data");
            return false;
        }
        done += n;
    }
    return true;
}

bool Library::read(Handle h, uint8_t *data, size_t size, QString *error)
{
    size_t done = 0;
    while (done < size) {
        uint32_t n = 0;
        if (!ok(pRead(h, data + done, uint32_t(size - done), &n), "FT_Read", error))
            return false;
        if (n == 0) {   // the timeout of the handle passed without a byte
            if (error)
                *error = QObject::tr("FTDI: the chip did not answer (the cable is unplugged or without power?)");
            return false;
        }
        done += n;
    }
    return true;
}

} // namespace d2xx
