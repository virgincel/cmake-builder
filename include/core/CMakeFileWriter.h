#pragma once

#include <QJsonObject>
#include <QString>

namespace cmb {

// Prefixes the generated text with a marker and a checksum of the rest.
QString withHeader(const QString &body);

// The same for a JSON file, such as CMakePresets.json.
QString jsonWithChecksum(QJsonObject object);

// True when the text came from this app and has not been edited since.
bool isUntouchedGeneratedText(const QString &text);

enum class ExistingFile {
    None,           // nothing there
    Identical,      // already contains exactly the new text
    OursUnmodified, // our earlier output, safe to replace
    Foreign         // hand-written, hand-edited or unreadable: ask first
};

ExistingFile inspectExisting(const QString &path, const QString &newText);

// Copies path to path.bak (or .bak1, .bak2, ...). Never overwrites a backup.
bool backupFile(const QString &path, QString *backupPath, QString *error);

bool writeTextFile(const QString &path, const QString &text, QString *error);

} // namespace cmb
