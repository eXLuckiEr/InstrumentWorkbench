#pragma once
#include <QTimer>

#include "hidapidyn.h"
#include "iwp/itransport.h"

// A USB HID device as a byte stream: the bridges "UART over HID" (WCH CH9329 and similar, Silicon Labs CP2110) that
// instruments such as the UNI-T UT61E+ use for their PC link. hidapi is loaded at run time (hidapidyn.h).
// Config:
//   "device":     "1a86:e429"  (hexadecimal vendor:product; ":serial" may follow to pick one of several equal devices)
//   "path":       optional, the exact hidapi path of the device (overrides "device")
//   "reportSize": 64   bytes of one input/output report (without the report id)
//   "reportFormat": "raw"  every report is passed on as it is, writes are padded with zeros to reportSize
//                   "len"  the first byte of a report is the number of data bytes after it (CP2110 style)
// The device has no numbered reports in either case (report id 0).
class HidTransport : public iwp::ITransport
{
    Q_OBJECT
public:
    using iwp::ITransport::ITransport;
    QString typeId() const override { return QStringLiteral("hid"); }

    // "1a86:e429" or "1a86:e429:SERIAL"; false when it is not of this form.
    static bool parseDevice(const QString &text, quint16 *vid, quint16 *pid, QString *serial);

protected:
    void doOpen(const QVariantMap &config) override;
    void doClose() override;
    qint64 doWrite(const QByteArray &data) override;

private:
    void poll();
    void release();
    static QString availableText();

    QTimer *m_timer = nullptr;   // created in the worker thread
    hidapi::Handle m_handle = nullptr;
    int m_reportSize = 64;
    bool m_lengthFraming = false;
};
