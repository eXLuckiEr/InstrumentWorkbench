#pragma once
#include <QObject>

#include "iwp/ifactories.h"

// A JTAG cable on an FTDI MPSSE chip: endpoint of kind "jtag".
class FtdiJtagPlugin : public QObject, public iwp::IEndpointFactory
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID IWP_ENDPOINT_FACTORY_IID FILE "ftdijtag.json")
    Q_INTERFACES(iwp::IEndpointFactory)
public:
    QString kind() const override { return QStringLiteral("jtag"); }
    QString typeId() const override { return QStringLiteral("jtag-ftdi"); }
    QString displayName() const override { return tr("JTAG cable (FTDI: Digilent HS2/HS3, FT2232H...)"); }
    QVariantMap defaultConfig() const override;
    iwp::IEndpoint *create() override;
    iwp::ConfigEditor *createConfigEditor(QWidget *parent) override;
};
