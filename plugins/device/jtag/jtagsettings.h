#pragma once
#include <QString>

// What the user edits, kept in QSettings group "jtag". The page saves it, the session reads it when it
// starts and on "reload".
struct JtagSettings {
    QString bsdlDir;        // the folder with *.bsdl files; empty = defaultDir()
    int periodMs = 200;     // how often the pins are read

    static JtagSettings load();
    void save() const;
    static QString defaultDir();   // <application data>/bsdl
    QString effectiveDir() const { return bsdlDir.trimmed().isEmpty() ? defaultDir() : bsdlDir.trimmed(); }
};
