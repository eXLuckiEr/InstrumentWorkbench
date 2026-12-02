#pragma once
#include "iwp/configeditor.h"

// Settings of the HID transport: the device (a list with Rescan, or typed as vendor:product), report size, framing.
class HidConfigEditor : public iwp::FormConfigEditor
{
    Q_OBJECT
public:
    explicit HidConfigEditor(QWidget *parent = nullptr);
};
