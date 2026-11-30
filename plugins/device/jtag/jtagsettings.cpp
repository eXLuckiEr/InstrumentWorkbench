#include "jtagsettings.h"

#include <QSettings>
#include <QStandardPaths>

JtagSettings JtagSettings::load()
{
    QSettings s;
    s.beginGroup(QStringLiteral("jtag"));
    JtagSettings j;
    j.bsdlDir = s.value("bsdlDir").toString();
    j.periodMs = qBound(20, s.value("period", 200).toInt(), 5000);
    return j;
}

void JtagSettings::save() const
{
    QSettings s;
    s.beginGroup(QStringLiteral("jtag"));
    s.setValue("bsdlDir", bsdlDir);
    s.setValue("period", periodMs);
}

QString JtagSettings::defaultDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/bsdl");
}
