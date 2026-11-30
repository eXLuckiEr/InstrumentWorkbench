#pragma once
#include <QList>
#include <QString>
#include <cstdint>

class QLibrary;

// libusb-1.0, loaded at run time. Only what a programmer with bulk endpoints needs.
namespace usb {

using Handle = void *;

struct DeviceInfo {
    uint16_t vid = 0, pid = 0;
    QString path;     // "bus-port.port": the same before and after the device re-enumerates
    QString text() const;
};

class Library
{
public:
    static Library &instance();

    // Loads libusb-1.0; false and a message (what to install) when it is not there.
    bool load(QString *error);
    // The devices of a vendor that are connected now.
    QList<DeviceInfo> list(uint16_t vid, QString *error);

    // Opens the device. With `claim` it also takes interface 0 (needed for the bulk endpoints); the control
    // transfers of a firmware download do not need it, and a cable without firmware may not have the interface yet.
    Handle open(const DeviceInfo &info, QString *error, bool claim = true);
    void close(Handle h);   // releases the interface if it was taken, then closes
    // Control transfer of the vendor type, host to device (the firmware download uses it).
    bool vendorOut(Handle h, uint8_t request, uint16_t value, const uint8_t *data, uint16_t size, QString *error);
    // Reads the configuration descriptor: `alts` gets the alternate settings of interface 0 that have both bulk
    // endpoints OUT 0x04 and IN 0x88 (the JTAG pipe), `all` gets "alt:endpoint ..." of every bulk endpoint.
    bool bulkEndpoints(Handle h, QList<uint8_t> *alts, QString *all);
    bool vendorIn(Handle h, uint8_t request, uint8_t *data, uint16_t size);   // control transfer, device to host
    void clearHalt(Handle h, uint8_t endpoint);   // clears a stalled / stuck endpoint
    bool setAlt(Handle h, uint8_t alt, QString *error);   // selects an alternate setting of interface 0
    bool bulkWrite(Handle h, uint8_t endpoint, const uint8_t *data, int size, int timeoutMs, QString *error);
    // Reads what one transfer brings (at most `capacity` bytes) into `data`; `got` may be 0 on a timeout without error.
    bool bulkRead(Handle h, uint8_t endpoint, uint8_t *data, int capacity, int timeoutMs, int *got, QString *error);

private:
    Library() = default;
    QString describe(int code, const char *what) const;

    QLibrary *m_lib = nullptr;
    bool m_tried = false;
    QString m_loadError;
    void *m_ctx = nullptr;
};

} // namespace usb
