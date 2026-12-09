#pragma once
#include "iwp/configeditor.h"

// Settings of the GWU2X: which cable (by its place on the bus) and the TCK frequency, in one line.
class Gwu2xJtagConfigEditor : public iwp::FormConfigEditor
{
    Q_OBJECT
public:
    explicit Gwu2xJtagConfigEditor(QWidget *parent = nullptr);
};
