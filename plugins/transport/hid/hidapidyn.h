#pragma once
#include <QList>
#include <QString>

class QLibrary;

// hidapi (https://github.com/libusb/hidapi) loaded at run time. Only the few functions that are needed.
namespace hidapi {

struct DeviceInfo {
    quint16 vid = 0;
    quint16 pid = 0;
    QString path;
    QString serial;
    QString product;
    quint16 usagePage = 0;
    int interfaceNumber = -1;
    QString text() const;   // "1a86:e429 WCH UART TO KB-MS_V1.5 [serial]"
};

using Handle = void *;

class Library
{
public:
    static Library &instance();

    // false: the library is not there; *error says what to do.
    bool load(QString *error);
    QList<DeviceInfo> list(quint16 vid = 0, quint16 pid = 0);   // 0 = any
    Handle open(const QString &path, QString *error);
    void close(Handle h);
    // 0 = nothing now, >0 = bytes, <0 = the device is gone
    int read(Handle h, unsigned char *data, int size);
    // data = the report with the report id as the first byte (0 when the device has no numbered reports)
    int write(Handle h, const unsigned char *data, int size);
    QString lastError(Handle h) const;

private:
    Library() = default;
    bool m_tried = false;
    QString m_loadError;
    QLibrary *m_lib = nullptr;
};

} // namespace hidapi
