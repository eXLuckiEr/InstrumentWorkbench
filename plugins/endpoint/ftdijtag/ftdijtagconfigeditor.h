#pragma once
#include "iwp/configeditor.h"

// Settings of the FTDI cable: the chip, the TCK frequency and the layout of the pins. The values of the
// "custom" layout (lowValue, lowDir, highValue, highDir) stay in the JSON of the connection.
class FtdiJtagConfigEditor : public iwp::FormConfigEditor
{
    Q_OBJECT
public:
    explicit FtdiJtagConfigEditor(QWidget *parent = nullptr);
};
