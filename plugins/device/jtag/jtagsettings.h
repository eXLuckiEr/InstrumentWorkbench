#pragma once
#include <QMap>
#include <cstdint>
#include <QString>
#include <QStringList>

// What the user edits, kept in QSettings group "jtag". The page saves it, the session reads it when it
// starts and on "reload".
struct JtagSettings {
    QString bsdlDir;        // the folder with *.bsdl files; empty = defaultDir()
    int periodMs = 200;     // how often the pins are read
    QMap<QString, QStringList> netFiles;   // per device of the chain (netKey): constraint files (XDC, QSF, LPF) with its net names

    static JtagSettings load();
    void save() const;
    // Names a device of the chain: its place and its IDCODE without the version (the silicon revision), so a
    // file stays with its device after a change of revision but not when the devices are shuffled.
    static QString netKey(int index, uint32_t idcode);
    static QString defaultDir();   // <application data>/bsdl
    QString effectiveDir() const { return bsdlDir.trimmed().isEmpty() ? defaultDir() : bsdlDir.trimmed(); }
};
