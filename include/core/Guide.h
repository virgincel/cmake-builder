#pragma once

#include <QList>
#include <QString>

namespace cmb {

struct GuideTopic {
    QString id;
    QString category;
    QString title;
    int part;      // 1 = usable now, otherwise the development part that adds it
    QString what;  // what it is, in everyday words
    QString how;   // how to use it in this app
    QString code;  // what it looks like in CMakeLists.txt
};

constexpr int kCurrentPart = 7;

const QList<GuideTopic> &guideTopics();

} // namespace cmb
