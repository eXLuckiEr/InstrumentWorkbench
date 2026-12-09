#include "modbussettings.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>

using namespace modbusmap;

QByteArray ModbusSettings::toJson() const
{
    QJsonArray regs;
    for (const RegisterDef &d : registers) {
        QJsonObject o;
        o["name"] = QString::fromStdString(d.name);
        o["area"] = QString::fromLatin1(areaId(d.area));
        o["address"] = d.address;
        if (!isBits(d.area))
            o["format"] = QString::fromLatin1(iwp::modbus::formatName(d.format));
        if (d.scale != 1.0)
            o["scale"] = d.scale;
        if (d.offset != 0.0)
            o["offset"] = d.offset;
        if (!d.unit.empty())
            o["unit"] = QString::fromStdString(d.unit);
        if (d.writable)
            o["writable"] = true;
        if (!std::isnan(d.min))
            o["min"] = d.min;
        if (!std::isnan(d.max))
            o["max"] = d.max;
        regs.append(o);
    }
    QJsonObject root;
    root["unit"] = unit;
    root["periodMs"] = periodMs;
    root["maxGap"] = maxGap;
    root["maxRegisters"] = maxRegisters;
    root["traditionalAddresses"] = traditionalAddresses;
    root["lowWordFirst"] = lowWordFirst;
    root["byteSwap"] = byteSwap;
    root["registers"] = regs;
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

bool ModbusSettings::fromJson(const QByteArray &json, ModbusSettings &out, QString *error)
{
    auto bad = [error](const QString &text) {
        if (error)
            *error = text;
        return false;
    };
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &pe);
    if (!doc.isObject())
        return bad(pe.error != QJsonParseError::NoError ? pe.errorString() : QStringLiteral("not a JSON object"));
    const QJsonObject root = doc.object();
    ModbusSettings s;
    s.unit = qBound(0, root.value("unit").toInt(1), 255);
    s.periodMs = qBound(10, root.value("periodMs").toInt(500), 600000);
    s.maxGap = qBound(0, root.value("maxGap").toInt(4), 125);
    s.maxRegisters = qBound(1, root.value("maxRegisters").toInt(125), 125);
    s.traditionalAddresses = root.value("traditionalAddresses").toBool(false);
    s.lowWordFirst = root.value("lowWordFirst").toBool(false);
    s.byteSwap = root.value("byteSwap").toBool(false);
    for (const QJsonValue &v : root.value("registers").toArray()) {
        const QJsonObject o = v.toObject();
        RegisterDef d;
        d.name = o.value("name").toString().toStdString();
        if (!areaFromId(o.value("area").toString("holding").toStdString(), d.area))
            return bad(QStringLiteral("'%1': unknown area '%2'").arg(QString::fromStdString(d.name), o.value("area").toString()));
        d.address = o.value("address").toInt(-1);
        bool ok = true;
        d.format = iwp::modbus::formatFromName(o.value("format").toString("u16").toStdString(), &ok);
        if (!ok)
            return bad(QStringLiteral("'%1': unknown format '%2'").arg(QString::fromStdString(d.name), o.value("format").toString()));
        d.scale = o.value("scale").toDouble(1.0);
        d.offset = o.value("offset").toDouble(0.0);
        d.unit = o.value("unit").toString().toStdString();
        d.writable = o.value("writable").toBool(false);
        d.min = o.contains("min") ? o.value("min").toDouble() : kNone;
        d.max = o.contains("max") ? o.value("max").toDouble() : kNone;
        s.registers.push_back(d);
    }
    std::string problem;
    if (!validate(s.registers, problem))
        return bad(QString::fromStdString(problem));
    out = s;
    return true;
}

ModbusSettings ModbusSettings::load()
{
    QSettings q;
    q.beginGroup(QStringLiteral("modbus"));
    ModbusSettings s;
    ModbusSettings::fromJson(q.value(QStringLiteral("config")).toByteArray(), s, nullptr);   // nothing saved yet: the defaults
    return s;
}

void ModbusSettings::save() const
{
    QSettings q;
    q.beginGroup(QStringLiteral("modbus"));
    q.setValue(QStringLiteral("config"), toJson());
}
