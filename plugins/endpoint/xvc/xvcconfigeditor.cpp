#include "xvcconfigeditor.h"

#include <QLineEdit>

XvcConfigEditor::XvcConfigEditor(QWidget *parent) : iwp::FormConfigEditor(parent)
{
    addText(QStringLiteral("host"), tr("Server"), tr("host name or address of the XVC server"));
    addInt(QStringLiteral("port"), tr("Port"), 1, 65535);
    addInt(QStringLiteral("tckKhz"), tr("TCK frequency"), 1, 100000, tr(" kHz"));
}

QString XvcConfigEditor::validate() const
{
    return config().value(QStringLiteral("host")).toString().trimmed().isEmpty() ? tr("Enter the address of the XVC server") : QString();
}
