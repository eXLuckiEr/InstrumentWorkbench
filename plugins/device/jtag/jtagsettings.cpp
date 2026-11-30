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
    s.endGroup();
    s.beginGroup(QStringLiteral("jtag/nets"));
    for (const QString &key : s.childKeys()) {
        const QStringList files = s.value(key).toStringList();
        if (!files.isEmpty())
            j.netFiles.insert(key, files);
    }
    return j;
}

void JtagSettings::save() const
{
    QSettings s;
    s.beginGroup(QStringLiteral("jtag"));
    s.setValue("bsdlDir", bsdlDir);
    s.setValue("period", periodMs);
    s.endGroup();
    s.remove(QStringLiteral("jtag/nets"));
    s.beginGroup(QStringLiteral("jtag/nets"));
    for (auto it = netFiles.cbegin(); it != netFiles.cend(); ++it)
        if (!it.value().isEmpty())
            s.setValue(it.key(), it.value());
}

QString JtagSettings::netKey(int index, uint32_t idcode)
{
    return QStringLiteral("%1_%2").arg(index).arg(idcode & 0x0FFFFFFFu, 7, 16, QLatin1Char('0'));
}

QString JtagSettings::defaultDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/bsdl");
}
