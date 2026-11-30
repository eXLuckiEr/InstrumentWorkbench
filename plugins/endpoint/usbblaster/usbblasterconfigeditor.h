#pragma once
#include "iwp/configeditor.h"

// Settings of the USB-Blaster II: which cable (by its place on the bus) and the firmware file.
class UsbBlasterConfigEditor : public iwp::FormConfigEditor
{
    Q_OBJECT
public:
    explicit UsbBlasterConfigEditor(QWidget *parent = nullptr);
};
