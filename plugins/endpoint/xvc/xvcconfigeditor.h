#pragma once
#include "iwp/configeditor.h"

// Settings of the XVC cable: the server and the TCK frequency.
class XvcConfigEditor : public iwp::FormConfigEditor
{
    Q_OBJECT
public:
    explicit XvcConfigEditor(QWidget *parent = nullptr);
    QString validate() const override;
};
