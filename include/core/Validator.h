#pragma once

#include "core/Project.h"
#include "core/Scanner.h"

#include <QList>
#include <QString>

namespace cmb {

enum class Severity { Error, Warning };

struct Issue {
    Severity severity;
    QString message; // plain English, says how to fix it
    QString topic;   // feature guide topic id
};

QList<Issue> validate(const Project &project, const QList<FileSet> &files,
                      const QString &root);

bool hasErrors(const QList<Issue> &issues);

} // namespace cmb
