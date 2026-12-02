#include "hidapidyn.h"

#include <QCoreApplication>
#include <QLibrary>
#include <QStringList>

namespace hidapi {

namespace {

// The beginning of struct hid_device_info: the same in all hidapi versions (later versions only add fields after "next").
struct RawInfo {
    char *path;
    unsigned short vendor_id;
    unsigned short product_id;
    wchar_t *serial_number;
    unsigned short release_number;
    wchar_t *manufacturer_string;
    wchar_t *product_string;
    unsigned short usage_page;
    unsigned short usage;
    int interface_number;
    RawInfo *next;
};

using FnInit = int (*)();
using FnEnumerate = RawInfo *(*)(unsigned short, unsigned short);
using FnFreeEnumeration = void (*)(RawInfo *);
using FnOpenPath = void *(*)(const char *);
using FnClose = void (*)(void *);
using FnReadTimeout = int (*)(void *, unsigned char *, size_t, int);
using FnWrite = int (*)(void *, const unsigned char *, size_t);
using FnError = const wchar_t *(*)(void *);

FnInit pInit = nullptr;
FnEnumerate pEnumerate = nullptr;
FnFreeEnumeration pFreeEnumeration = nullptr;
FnOpenPath pOpenPath = nullptr;
FnClose pClose = nullptr;
FnReadTimeout pReadTimeout = nullptr;
FnWrite pWrite = nullptr;
FnError pError = nullptr;

QString fromWide(const wchar_t *s)
{
    return s ? QString::fromWCharArray(s) : QString();
}

} // namespace

QString DeviceInfo::text() const
{
    QString t = QStringLiteral("%1:%2").arg(vid, 4, 16, QLatin1Char('0')).arg(pid, 4, 16, QLatin1Char('0'));
    if (!product.isEmpty())
        t += QLatin1Char(' ') + product;
    if (!serial.isEmpty())
        t += QStringLiteral(" [%1]").arg(serial);
    return t;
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
        // Where to look: the file named by IWP_HIDAPI_LIB, the folder of the application, Homebrew, the usual search of the system.
        QStringList names;
        const QString custom = qEnvironmentVariable("IWP_HIDAPI_LIB");
        if (!custom.isEmpty())
            names << custom;
        const QString appDir = QCoreApplication::applicationDirPath();
#if defined(Q_OS_WIN)
        names << appDir + QStringLiteral("/hidapi.dll") << QStringLiteral("hidapi");
#elif defined(Q_OS_MACOS)
        names << appDir + QStringLiteral("/libhidapi.dylib") << QStringLiteral("/opt/homebrew/lib/libhidapi.dylib")
              << QStringLiteral("/usr/local/lib/libhidapi.dylib") << QStringLiteral("libhidapi");
#else
        names << appDir + QStringLiteral("/libhidapi-hidraw.so.0") << QStringLiteral("libhidapi-hidraw.so.0")
              << QStringLiteral("libhidapi-libusb.so.0") << QStringLiteral("libhidapi");
#endif
        for (const QString &n : names) {
            m_lib->setFileName(n);
            if (m_lib->load())
                break;
        }
        if (!m_lib->isLoaded()) {
            m_loadError = QObject::tr("The hidapi library was not found. macOS: brew install hidapi. Linux: install libhidapi-hidraw0 "
                                      "(and a udev rule for the device). Windows: hidapi.dll next to the program. A library in another "
                                      "place can be named by the environment variable IWP_HIDAPI_LIB (the full path of the file).");
        } else {
            pInit = reinterpret_cast<FnInit>(m_lib->resolve("hid_init"));
            pEnumerate = reinterpret_cast<FnEnumerate>(m_lib->resolve("hid_enumerate"));
            pFreeEnumeration = reinterpret_cast<FnFreeEnumeration>(m_lib->resolve("hid_free_enumeration"));
            pOpenPath = reinterpret_cast<FnOpenPath>(m_lib->resolve("hid_open_path"));
            pClose = reinterpret_cast<FnClose>(m_lib->resolve("hid_close"));
            pReadTimeout = reinterpret_cast<FnReadTimeout>(m_lib->resolve("hid_read_timeout"));
            pWrite = reinterpret_cast<FnWrite>(m_lib->resolve("hid_write"));
            pError = reinterpret_cast<FnError>(m_lib->resolve("hid_error"));
            if (!pInit || !pEnumerate || !pFreeEnumeration || !pOpenPath || !pClose || !pReadTimeout || !pWrite) {
                m_loadError = QObject::tr("The library %1 is not hidapi (functions are missing).").arg(m_lib->fileName());
                m_lib->unload();
            } else if (pInit() != 0) {
                m_loadError = QObject::tr("hidapi could not be initialized.");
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

QList<DeviceInfo> Library::list(quint16 vid, quint16 pid)
{
    QList<DeviceInfo> out;
    if (!load(nullptr))
        return out;
    RawInfo *all = pEnumerate(vid, pid);
    for (const RawInfo *p = all; p; p = p->next) {
        DeviceInfo d;
        d.vid = p->vendor_id;
        d.pid = p->product_id;
        d.path = QString::fromLocal8Bit(p->path ? p->path : "");
        d.serial = fromWide(p->serial_number);
        d.product = fromWide(p->product_string);
        d.usagePage = p->usage_page;
        d.interfaceNumber = p->interface_number;
        out << d;
    }
    if (all)
        pFreeEnumeration(all);
    return out;
}

Handle Library::open(const QString &path, QString *error)
{
    if (!load(error))
        return nullptr;
    Handle h = pOpenPath(path.toLocal8Bit().constData());
    if (!h && error)
        *error = QObject::tr("hidapi could not open %1.").arg(path);
    return h;
}

void Library::close(Handle h)
{
    if (h && m_lib && m_lib->isLoaded())
        pClose(h);
}

int Library::read(Handle h, unsigned char *data, int size)
{
    return pReadTimeout(h, data, static_cast<size_t>(size), 0);
}

int Library::write(Handle h, const unsigned char *data, int size)
{
    return pWrite(h, data, static_cast<size_t>(size));
}

QString Library::lastError(Handle h) const
{
    return pError ? fromWide(pError(h)) : QString();
}

} // namespace hidapi
