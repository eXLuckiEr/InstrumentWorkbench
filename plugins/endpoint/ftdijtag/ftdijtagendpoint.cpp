#include "ftdijtagendpoint.h"

#include "d2xx.h"

namespace {
const char *typeName(uint32_t type)
{
    switch (type) {
    case 6: return "FT2232H";
    case 7: return "FT4232H";
    case 8: return "FT232H";
    case 4: return "FT2232C";
    default: return "FTDI";
    }
}
}

FtdiJtagEndpoint::FtdiJtagEndpoint(QObject *parent) : iwp::JtagEndpoint(parent) {}

FtdiJtagEndpoint::~FtdiJtagEndpoint()
{
    if (m_handle)
        d2xx::Library::instance().close(m_handle);
}

void FtdiJtagEndpoint::doOpen(const QVariantMap &config)
{
    d2xx::Library &lib = d2xx::Library::instance();
    doClose();

    QString error;
    const QList<d2xx::DeviceInfo> devices = lib.devices(&error);
    if (!error.isEmpty()) {
        fail(error);
        return;
    }
    const QString wanted = config.value("device").toString().trimmed();
    const d2xx::DeviceInfo *chosen = nullptr;
    for (int pass = 0; pass < 2 && !chosen; ++pass) {   // the chips known to have an MPSSE first, then the ones that may have it
        for (const d2xx::DeviceInfo &d : devices) {
            if (pass == 0 ? !d.mpsse() : !d.mpssePossible())
                continue;
            if (wanted.isEmpty() || d.serial == wanted) {
                chosen = &d;
                break;
            }
        }
    }
    if (!chosen) {
        QStringList seen;
        for (const d2xx::DeviceInfo &d : devices)
            seen << d.text();
        fail(wanted.isEmpty() ? tr("No FTDI chip with MPSSE found (%1)").arg(seen.isEmpty() ? tr("nothing is connected") : seen.join(QStringLiteral("; ")))
                              : tr("The FTDI device %1 is not connected").arg(wanted));
        return;
    }

    jtag::MpsseLayout layout;
    const QString mode = config.value("layout", "auto").toString();
    if (mode == QLatin1String("custom")) {
        layout.lowValue = uint8_t(config.value("lowValue", 0x08).toInt());
        layout.lowDir = uint8_t(config.value("lowDir", 0x0B).toInt());
        layout.highValue = uint8_t(config.value("highValue", 0x00).toInt());
        layout.highDir = uint8_t(config.value("highDir", 0x00).toInt());
    } else if (mode == QLatin1String("digilent")
               || (mode == QLatin1String("auto") && chosen->description.contains(QStringLiteral("Digilent"), Qt::CaseInsensitive))) {
        layout = jtag::digilentLayout();
    } else if (!jtag::findLayout(mode.toStdString(), layout)) {
        layout = jtag::standardLayout();   // "standard" or an unknown name
    }
    const int khz = qBound(1, config.value("tckKhz", 6000).toInt(), 30000);

    m_handle = lib.open(chosen->index, &error);
    if (!m_handle) {
        fail(error);
        return;
    }
    if (!lib.setupMpsse(m_handle, &error)) {
        doClose();
        fail(error);
        return;
    }
    m_adapter = std::make_unique<jtag::MpsseAdapter>(static_cast<jtag::IMpssePipe &>(*this), layout,
                                                    (chosen->type == 3 || chosen->type == 4) ? jtag::cSeriesChip() : jtag::hSeriesChip());
    std::string err;
    double hz = 0;
    if (!m_adapter->init(khz * 1000.0, &hz, err)) {
        doClose();
        fail(QString::fromStdString(err));
        return;
    }
    m_info = tr("%1 %2, TCK %3 kHz").arg(QString::fromLatin1(typeName(chosen->type)), chosen->serial).arg(hz / 1000.0, 0, 'f', 0);
    setState(State::Online);
}

void FtdiJtagEndpoint::doClose()
{
    m_adapter.reset();
    if (m_handle) {
        d2xx::Library::instance().close(m_handle);
        m_handle = nullptr;
    }
}

bool FtdiJtagEndpoint::doShift(const std::vector<uint8_t> &tms, const std::vector<uint8_t> &tdi, std::vector<uint8_t> &tdo, QString *error)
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

bool FtdiJtagEndpoint::write(const uint8_t *data, size_t size, std::string &err)
{
    QString e;
    if (d2xx::Library::instance().write(m_handle, data, size, &e))
        return true;
    err = e.toStdString();
    return false;
}

bool FtdiJtagEndpoint::read(uint8_t *data, size_t size, std::string &err)
{
    QString e;
    if (d2xx::Library::instance().read(m_handle, data, size, &e))
        return true;
    err = e.toStdString();
    return false;
}
