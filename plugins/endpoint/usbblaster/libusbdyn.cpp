#include "libusbdyn.h"

#include <QCoreApplication>
#include <QLibrary>

namespace usb {
namespace {

struct Descriptor {   // libusb_device_descriptor
    uint8_t bLength, bDescriptorType;
    uint16_t bcdUSB;
    uint8_t bDeviceClass, bDeviceSubClass, bDeviceProtocol, bMaxPacketSize0;
    uint16_t idVendor, idProduct, bcdDevice;
    uint8_t iManufacturer, iProduct, iSerialNumber, bNumConfigurations;
};

using FnInit = int (*)(void **);
using FnExit = void (*)(void *);
using FnList = intptr_t (*)(void *, void ***);
using FnFreeList = void (*)(void **, int);
using FnDescriptor = int (*)(void *, Descriptor *);
using FnBus = uint8_t (*)(void *);
using FnPorts = int (*)(void *, uint8_t *, int);
using FnOpen = int (*)(void *, void **);
using FnClose = void (*)(void *);
using FnClaim = int (*)(void *, int);
using FnControl = int (*)(void *, uint8_t, uint8_t, uint16_t, uint16_t, unsigned char *, uint16_t, unsigned);
using FnAlt = int (*)(void *, int, int);
using FnHalt = int (*)(void *, unsigned char);
using FnBulk = int (*)(void *, unsigned char, unsigned char *, int, int *, unsigned);
using FnErrorName = const char *(*)(int);
using FnAutoDetach = int (*)(void *, int);

FnInit pInit;
FnExit pExit;
FnList pList;
FnFreeList pFreeList;
FnDescriptor pDescriptor;
FnBus pBus;
FnPorts pPorts;
FnOpen pOpen;
FnClose pClose;
FnClaim pClaim, pRelease;
FnControl pControl;
FnBulk pBulk;
FnAlt pAlt;
FnHalt pHalt;
FnErrorName pErrorName;
FnAutoDetach pAutoDetach;   // optional (not on every platform)

constexpr int kTimeoutError = -7;   // LIBUSB_ERROR_TIMEOUT

} // namespace

QString DeviceInfo::text() const
{
    return QStringLiteral("%1:%2 [%3]").arg(vid, 4, 16, QLatin1Char('0')).arg(pid, 4, 16, QLatin1Char('0')).arg(path);
}

Library &Library::instance()
{
    static Library lib;
    return lib;
}

QString Library::describe(int code, const char *what) const
{
    return QObject::tr("libusb: %1 failed: %2 (%3)").arg(QString::fromLatin1(what), pErrorName ? QString::fromLatin1(pErrorName(code)) : QString(), QString::number(code));
}

bool Library::load(QString *error)
{
    if (!m_tried) {
        m_tried = true;
        m_lib = new QLibrary;
        // Where to look: the file named by IWP_LIBUSB_LIB, the folder of the application, Homebrew, the system's usual search.
        QStringList names;
        const QString custom = qEnvironmentVariable("IWP_LIBUSB_LIB");
        if (!custom.isEmpty())
            names << custom;
        const QString appDir = QCoreApplication::applicationDirPath();
#if defined(Q_OS_WIN)
        names << appDir + QStringLiteral("/libusb-1.0.dll") << QStringLiteral("libusb-1.0");
#elif defined(Q_OS_MACOS)
        names << appDir + QStringLiteral("/libusb-1.0.dylib") << QStringLiteral("/opt/homebrew/lib/libusb-1.0.dylib")
              << QStringLiteral("/usr/local/lib/libusb-1.0.dylib") << QStringLiteral("libusb-1.0");
#else
        names << appDir + QStringLiteral("/libusb-1.0.so.0") << QStringLiteral("libusb-1.0.so.0") << QStringLiteral("libusb-1.0");
#endif
        for (const QString &n : names) {
            m_lib->setFileName(n);
            if (m_lib->load())
                break;
        }
        if (!m_lib->isLoaded()) {
            m_loadError = QObject::tr("The libusb-1.0 library was not found. macOS: brew install libusb. Linux: install libusb-1.0 "
                                      "(and a udev rule for the cable). Windows: libusb-1.0.dll next to the program, and the cable bound to "
                                      "the WinUSB driver (Zadig). A library in another place can be named by the environment variable "
                                      "IWP_LIBUSB_LIB (the full path of the file).");
        } else {
            pInit = reinterpret_cast<FnInit>(m_lib->resolve("libusb_init"));
            pExit = reinterpret_cast<FnExit>(m_lib->resolve("libusb_exit"));
            pList = reinterpret_cast<FnList>(m_lib->resolve("libusb_get_device_list"));
            pFreeList = reinterpret_cast<FnFreeList>(m_lib->resolve("libusb_free_device_list"));
            pDescriptor = reinterpret_cast<FnDescriptor>(m_lib->resolve("libusb_get_device_descriptor"));
            pBus = reinterpret_cast<FnBus>(m_lib->resolve("libusb_get_bus_number"));
            pPorts = reinterpret_cast<FnPorts>(m_lib->resolve("libusb_get_port_numbers"));
            pOpen = reinterpret_cast<FnOpen>(m_lib->resolve("libusb_open"));
            pClose = reinterpret_cast<FnClose>(m_lib->resolve("libusb_close"));
            pClaim = reinterpret_cast<FnClaim>(m_lib->resolve("libusb_claim_interface"));
            pRelease = reinterpret_cast<FnClaim>(m_lib->resolve("libusb_release_interface"));
            pControl = reinterpret_cast<FnControl>(m_lib->resolve("libusb_control_transfer"));
            pBulk = reinterpret_cast<FnBulk>(m_lib->resolve("libusb_bulk_transfer"));
            pAlt = reinterpret_cast<FnAlt>(m_lib->resolve("libusb_set_interface_alt_setting"));
            pHalt = reinterpret_cast<FnHalt>(m_lib->resolve("libusb_clear_halt"));
            pErrorName = reinterpret_cast<FnErrorName>(m_lib->resolve("libusb_error_name"));
            pAutoDetach = reinterpret_cast<FnAutoDetach>(m_lib->resolve("libusb_set_auto_detach_kernel_driver"));
            if (!pInit || !pList || !pFreeList || !pDescriptor || !pBus || !pOpen || !pClose || !pClaim || !pRelease || !pControl || !pBulk) {
                m_loadError = QObject::tr("The library %1 is not libusb-1.0 (functions are missing).").arg(m_lib->fileName());
                m_lib->unload();
            } else if (pInit(&m_ctx) != 0) {
                m_loadError = QObject::tr("libusb could not be initialized.");
                m_lib->unload();
            }
        }
    }
    if (m_lib && m_lib->isLoaded())
        return true;
    if (error)
        *error = m_loadError;
    return false;
}

QList<DeviceInfo> Library::list(uint16_t vid, QString *error)
{
    QList<DeviceInfo> out;
    if (!load(error))
        return out;
    void **devices = nullptr;
    const intptr_t count = pList(m_ctx, &devices);
    if (count < 0) {
        if (error)
            *error = describe(int(count), "libusb_get_device_list");
        return out;
    }
    for (intptr_t i = 0; i < count; ++i) {
        Descriptor d{};
        if (pDescriptor(devices[i], &d) != 0 || d.idVendor != vid)
            continue;
        DeviceInfo info;
        info.vid = d.idVendor;
        info.pid = d.idProduct;
        uint8_t ports[8] = {0};
        const int n = pPorts ? pPorts(devices[i], ports, 8) : 0;
        QStringList p;
        for (int k = 0; k < n; ++k)
            p << QString::number(ports[k]);
        info.path = QStringLiteral("%1-%2").arg(pBus(devices[i])).arg(p.join(QLatin1Char('.')));
        out.append(info);
    }
    pFreeList(devices, 1);
    return out;
}

Handle Library::open(const DeviceInfo &info, QString *error, bool claim)
{
    if (!load(error))
        return nullptr;
    void **devices = nullptr;
    const intptr_t count = pList(m_ctx, &devices);
    Handle handle = nullptr;
    QString failure = QObject::tr("The USB device %1 is not connected").arg(info.text());
    for (intptr_t i = 0; i < count && !handle; ++i) {
        Descriptor d{};
        if (pDescriptor(devices[i], &d) != 0 || d.idVendor != info.vid || d.idProduct != info.pid)
            continue;
        uint8_t ports[8] = {0};
        const int n = pPorts ? pPorts(devices[i], ports, 8) : 0;
        QStringList p;
        for (int k = 0; k < n; ++k)
            p << QString::number(ports[k]);
        if (QStringLiteral("%1-%2").arg(pBus(devices[i])).arg(p.join(QLatin1Char('.'))) != info.path)
            continue;
        void *h = nullptr;
        const int rc = pOpen(devices[i], &h);
        if (rc != 0) {
            failure = describe(rc, "libusb_open") + QObject::tr(" (on Windows the cable must be bound to the WinUSB driver, on Linux a udev rule is needed)");
            continue;
        }
        if (pAutoDetach)
            pAutoDetach(h, 1);
        const int cl = claim ? pClaim(h, 0) : 0;
        if (cl != 0) {
            failure = describe(cl, "libusb_claim_interface (interface 0)") + QObject::tr(" (is Quartus or another program using the cable?)");
            pClose(h);
            continue;
        }
        handle = h;
    }
    pFreeList(devices, 1);
    if (!handle && error)
        *error = failure;
    return handle;
}

void Library::close(Handle h)
{
    if (!h)
        return;
    pRelease(h, 0);   // harmless (an error that is not looked at) when the interface was not taken
    pClose(h);
}

bool Library::vendorOut(Handle h, uint8_t request, uint16_t value, const uint8_t *data, uint16_t size, QString *error)
{
    // 0x40: host to device, vendor, device
    const int rc = pControl(h, 0x40, request, value, 0, const_cast<unsigned char *>(data), size, 100);
    if (rc < 0) {
        if (error)
            *error = describe(rc, "control transfer");
        return false;
    }
    return true;
}

bool Library::bulkEndpoints(Handle h, QList<uint8_t> *alts, QString *all)
{
    alts->clear();
    uint8_t buf[512] = {};
    // 0x80: device to host, standard, device; GET_DESCRIPTOR (6), configuration 0 (0x0200)
    int rc = pControl(h, 0x80, 6, 0x0200, 0, buf, 9, 500);
    if (rc < 9)
        return false;
    const int total = qMin<int>(buf[2] | (buf[3] << 8), int(sizeof buf));
    rc = pControl(h, 0x80, 6, 0x0200, 0, buf, uint16_t(total), 500);
    if (rc < 2)
        return false;
    // The USB-Blaster II has no endpoints in alternate setting 0: they appear in later ones, one of which must be
    // selected. The JTAG pipe is OUT 0x04 / IN 0x88, so the settings that have both are the candidates.
    int iface = -1, cur = 0;
    bool has04 = false, has88 = false;
    QStringList list;
    auto settle = [&]() {
        if (iface == 0 && has04 && has88)
            alts->append(uint8_t(cur));
    };
    for (int i = 0; i + 1 < rc && buf[i] >= 2; i += buf[i]) {
        const int type = buf[i + 1];
        if (type == 4 && i + 4 < rc) {
            settle();
            iface = buf[i + 2];
            cur = buf[i + 3];
            has04 = has88 = false;
        } else if (type == 5 && i + 3 < rc) {
            const uint8_t addr = buf[i + 2];
            if ((buf[i + 3] & 3) != 2)
                continue;
            list << QStringLiteral("%1:%2").arg(cur).arg(int(addr), 2, 16, QLatin1Char('0'));
            if (iface == 0) {
                has04 = has04 || addr == 0x04;
                has88 = has88 || addr == 0x88;
            }
        }
    }
    settle();
    if (all)
        *all = list.join(QLatin1Char(' '));   // "alt:endpoint" of every bulk endpoint
    return true;
}

bool Library::vendorIn(Handle h, uint8_t request, uint8_t *data, uint16_t size)
{
    // 0xC0: device to host, vendor, device
    return pControl(h, 0xC0, request, 0, 0, data, size, 100) >= 0;
}

void Library::clearHalt(Handle h, uint8_t endpoint)
{
    if (pHalt)
        pHalt(h, endpoint);   // the result is not looked at: a healthy endpoint is not halted, and that is fine
}

bool Library::setAlt(Handle h, uint8_t alt, QString *error)
{
    if (!pAlt)
        return true;
    const int rc = pAlt(h, 0, alt);
    if (rc != 0) {
        if (error)
            *error = describe(rc, "libusb_set_interface_alt_setting");
        return false;
    }
    return true;
}

bool Library::bulkWrite(Handle h, uint8_t endpoint, const uint8_t *data, int size, int timeoutMs, QString *error)
{
    int done = 0;
    while (done < size) {
        int sent = 0;
        const int rc = pBulk(h, endpoint, const_cast<unsigned char *>(data) + done, size - done, &sent, unsigned(timeoutMs));
        if (rc != 0 && !(rc == kTimeoutError && sent > 0)) {
            if (error)
                *error = describe(rc, "bulk write");
            return false;
        }
        done += sent;
    }
    return true;
}

bool Library::bulkRead(Handle h, uint8_t endpoint, uint8_t *data, int capacity, int timeoutMs, int *got, QString *error)
{
    int n = 0;
    const int rc = pBulk(h, endpoint, data, capacity, &n, unsigned(timeoutMs));
    if (rc != 0 && rc != kTimeoutError) {
        if (error)
            *error = describe(rc, "bulk read");
        return false;
    }
    if (got)
        *got = n;
    return true;
}

} // namespace usb
