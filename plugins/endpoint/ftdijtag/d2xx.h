#pragma once
#include <QList>
#include <QString>
#include <cstdint>

class QLibrary;

// FTDI's D2XX library, loaded at run time. Only what MPSSE needs.
namespace d2xx {

using Handle = void *;

struct DeviceInfo {
    int index = 0;
    uint32_t type = 0;       // FT_DEVICE: 3 = unknown, 4 = FT2232C, 6 = FT2232H, 7 = FT4232H, 8 = FT232H
    QString serial;
    QString description;
    bool inUse = false;
    bool mpsse() const { return type == 6 || type == 7 || type == 8; }
    // An older or an emulated FTDI chip (FT2232C, or a type that D2XX does not know: the USB-JTAG of Tang boards is such a
    // thing, a microcontroller that plays an FT2232) may have an MPSSE too. Whether it does is decided by its answer.
    bool mpssePossible() const { return type == 3 || type == 4; }
    QString text() const;    // for a list
};

class Library
{
public:
    static Library &instance();

    // Loads ftd2xx; false and a message (what to install) when it is not there.
    bool load(QString *error);
    // All FTDI devices that are connected now (a dual channel chip shows up twice: A and B).
    QList<DeviceInfo> devices(QString *error);

    Handle open(int index, QString *error);
    void close(Handle h);
    // The MPSSE mode, buffers and timeouts as FTDI's application note AN_135 does it.
    bool setupMpsse(Handle h, QString *error);
    bool write(Handle h, const uint8_t *data, size_t size, QString *error);
    // Blocks until `size` bytes have come (timeout in the handle).
    bool read(Handle h, uint8_t *data, size_t size, QString *error);
    void purge(Handle h);

private:
    Library() = default;
    bool ok(uint32_t status, const char *what, QString *error) const;

    QLibrary *m_lib = nullptr;
    bool m_tried = false;
    QString m_loadError;
};

} // namespace d2xx
