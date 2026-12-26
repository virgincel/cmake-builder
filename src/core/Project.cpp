#include "core/Project.h"
#include "core/Scanner.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>

namespace cmb {
namespace {

const QStringList kTypeKeys{"executable", "static", "shared", "headerOnly"};
const QStringList kModeKeys{"scan", "glob", "manual"};
const QStringList kWarningKeys{"default", "more", "strict"};
const QStringList kKindKeys{"package", "pkgConfig", "fetch", "manual"};
const QStringList kSystemKeys{"any", "windows", "linux"};

QStringList toStringList(const QJsonValue &value)
{
    QStringList list;
    for (const QJsonValue &item : value.toArray())
        if (item.isString())
            list << item.toString();
    return list;
}

int indexOr(const QStringList &keys, const QJsonValue &value, int fallback)
{
    const int i = keys.indexOf(value.toString());
    return i < 0 ? fallback : i;
}

} // namespace

bool isReservedOption(const QString &name)
{
    return name.startsWith("CMAKE_") || name == "BUILD_SHARED_LIBS" || name == "BUILD_TESTING";
}

QString sanitizeName(const QString &raw)
{
    QString name = raw.trimmed();
    name.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_.+-]+")), QStringLiteral("_"));
    return name.isEmpty() ? QStringLiteral("MyProject") : name;
}

namespace {

QJsonArray linksToJson(const QList<Link> &list)
{
    QJsonArray array;
    for (const Link &link : list)
        array.append(QJsonObject{{"target", link.target}, {"passOn", link.passOn}});
    return array;
}

QList<Link> linksFromJson(const QJsonValue &value)
{
    QList<Link> list;
    for (const QJsonValue &item : value.toArray()) {
        const QJsonObject link = item.toObject();
        list.append({link.value("target").toInt(), link.value("passOn").toBool()});
    }
    return list;
}

QJsonObject dependencyToJson(const Dependency &d)
{
    return QJsonObject{
        {"id", d.id},
        {"kind", kKindKeys.at(static_cast<int>(d.kind))},
        {"name", d.name},
        {"version", d.version},
        {"components", QJsonArray::fromStringList(d.components)},
        {"targets", QJsonArray::fromStringList(d.targets)},
        {"url", d.url},
        {"tag", d.tag},
        {"includeDirs", QJsonArray::fromStringList(d.includeDirs)},
        {"libraries", QJsonArray::fromStringList(d.libraries)},
        {"system", kSystemKeys.at(static_cast<int>(d.system))},
    };
}

Dependency dependencyFromJson(const QJsonObject &j)
{
    Dependency d;
    d.id = j.value("id").toInt(d.id);
    d.kind = static_cast<DependencyKind>(indexOr(kKindKeys, j.value("kind"), 0));
    d.name = j.value("name").toString();
    d.version = j.value("version").toString();
    d.components = toStringList(j.value("components"));
    d.targets = toStringList(j.value("targets"));
    d.url = j.value("url").toString();
    d.tag = j.value("tag").toString();
    d.includeDirs = toStringList(j.value("includeDirs"));
    d.libraries = toStringList(j.value("libraries"));
    d.system = static_cast<System>(indexOr(kSystemKeys, j.value("system"), 0));
    return d;
}

QJsonObject systemToJson(const SystemSettings &s)
{
    return QJsonObject{{"libraries", QJsonArray::fromStringList(s.libraries)},
                       {"definitions", QJsonArray::fromStringList(s.definitions)},
                       {"compileFlags", s.compileFlags}};
}

SystemSettings systemFromJson(const QJsonObject &j)
{
    return {toStringList(j.value("libraries")), toStringList(j.value("definitions")),
            j.value("compileFlags").toString()};
}

QJsonObject onlyOnToJson(const QMap<QString, System> &map)
{
    QJsonObject object;
    for (auto it = map.cbegin(); it != map.cend(); ++it)
        object.insert(it.key(), kSystemKeys.at(static_cast<int>(it.value())));
    return object;
}

QJsonObject targetToJson(const Target &target)
{
    return QJsonObject{
        {"id", target.id},
        {"name", target.name},
        {"type", kTypeKeys.at(static_cast<int>(target.type))},
        {"sourceMode", kModeKeys.at(static_cast<int>(target.sourceMode))},
        {"sourceFolders", QJsonArray::fromStringList(target.sourceFolders)},
        {"manualFiles", QJsonArray::fromStringList(target.manualFiles)},
        {"excludedFiles", QJsonArray::fromStringList(target.excludedFiles)},
        {"includeDirs", QJsonArray::fromStringList(target.includeDirs)},
        {"links", linksToJson(target.links)},
        {"uses", linksToJson(target.uses)},
        {"definitions", QJsonArray::fromStringList(target.definitions)},
        {"warnings", kWarningKeys.at(static_cast<int>(target.warnings))},
        {"compileFlags", target.compileFlags},
        {"windows", systemToJson(target.onWindows)},
        {"linux", systemToJson(target.onLinux)},
        {"onlyOn", onlyOnToJson(target.onlyOn)},
        {"inPackage", target.inPackage},
        {"beforeBuild", QJsonArray::fromStringList(target.beforeBuild)},
        {"afterBuild", QJsonArray::fromStringList(target.afterBuild)},
    };
}

Target targetFromJson(const QJsonObject &t, const QString &fallbackName)
{
    Target target;
    target.id = t.value("id").toInt(target.id);
    target.name = t.value("name").toString(fallbackName);
    target.type = static_cast<TargetType>(indexOr(kTypeKeys, t.value("type"), 0));
    target.sourceMode = static_cast<SourceMode>(indexOr(kModeKeys, t.value("sourceMode"), 0));
    if (t.contains("sourceFolders"))
        target.sourceFolders = toStringList(t.value("sourceFolders"));
    target.manualFiles = toStringList(t.value("manualFiles"));
    target.excludedFiles = toStringList(t.value("excludedFiles"));
    target.includeDirs = toStringList(t.value("includeDirs"));
    target.links = linksFromJson(t.value("links"));
    target.uses = linksFromJson(t.value("uses"));
    target.definitions = toStringList(t.value("definitions"));
    target.warnings = static_cast<Warnings>(indexOr(kWarningKeys, t.value("warnings"), 0));
    target.compileFlags = t.value("compileFlags").toString();
    target.inPackage = t.value("inPackage").toBool(true);
    target.beforeBuild = toStringList(t.value("beforeBuild"));
    target.afterBuild = toStringList(t.value("afterBuild"));
    target.onWindows = systemFromJson(t.value("windows").toObject());
    target.onLinux = systemFromJson(t.value("linux").toObject());
    const QJsonObject onlyOn = t.value("onlyOn").toObject();
    for (auto it = onlyOn.begin(); it != onlyOn.end(); ++it) {
        const auto system = static_cast<System>(indexOr(kSystemKeys, it.value(), 0));
        if (system != System::Any)
            target.onlyOn.insert(it.key(), system);
    }
    return target;
}

} // namespace

System Target::systemOf(const QString &path) const
{
    if (onlyOn.contains(path))
        return onlyOn.value(path);
    // Manual mode has no search folders, so only the file's own entry counts.
    if (sourceMode == SourceMode::Manual)
        return System::Any;
    QString best;
    for (const QString &folder : sourceFolders)
        if (onlyOn.contains(folder) && path.startsWith(folder + '/') && folder.size() > best.size())
            best = folder;
    return best.isEmpty() ? System::Any : onlyOn.value(best);
}

int Target::linkIndex(int targetId) const
{
    for (int i = 0; i < links.size(); ++i)
        if (links.at(i).target == targetId)
            return i;
    return -1;
}

int Target::useIndex(int dependencyId) const
{
    for (int i = 0; i < uses.size(); ++i)
        if (uses.at(i).target == dependencyId)
            return i;
    return -1;
}

int Project::indexOfDependency(int id) const
{
    for (int i = 0; i < dependencies.size(); ++i)
        if (dependencies.at(i).id == id)
            return i;
    return -1;
}

int Project::addDependency(Dependency dependency)
{
    dependency.id = 1;
    for (const Dependency &other : std::as_const(dependencies))
        dependency.id = qMax(dependency.id, other.id + 1);
    dependencies.append(dependency);
    return dependencies.size() - 1;
}

void Project::removeDependency(int index)
{
    if (index < 0 || index >= dependencies.size())
        return;
    const int id = dependencies.takeAt(index).id;
    for (Target &target : targets) {
        const int use = target.useIndex(id);
        if (use >= 0)
            target.uses.removeAt(use);
    }
}

bool Project::isUsed(int dependencyId) const
{
    for (const Target &target : targets)
        if (target.useIndex(dependencyId) >= 0)
            return true;
    return false;
}

int Project::indexOfTarget(int id) const
{
    for (int i = 0; i < targets.size(); ++i)
        if (targets.at(i).id == id)
            return i;
    return -1;
}

int Project::addTarget(TargetType type)
{
    Target target;
    target.type = type;
    for (const Target &other : std::as_const(targets))
        target.id = qMax(target.id, other.id + 1);
    const QString base = type == TargetType::Executable ? "tool" : "mylib";
    const auto taken = [this](const QString &n) {
        for (const Target &other : std::as_const(targets))
            if (other.name.compare(n, Qt::CaseInsensitive) == 0)
                return true;
        return false;
    };
    target.name = base;
    for (int n = 2; taken(target.name); ++n)
        target.name = base + QString::number(n);
    target.sourceMode = targets.first().sourceMode == SourceMode::ScanList ? SourceMode::ScanList
                                                                           : SourceMode::Glob;
    target.sourceFolders = QStringList{target.name};
    // Whatever uses a library needs to find its headers.
    if (type != TargetType::Executable)
        target.includeDirs = QStringList{target.name};
    targets.append(target);
    return targets.size() - 1;
}

bool Project::removeTarget(int index)
{
    if (targets.size() < 2 || index < 0 || index >= targets.size())
        return false;
    const int id = targets.takeAt(index).id;
    for (Target &target : targets) {
        const int link = target.linkIndex(id);
        if (link >= 0)
            target.links.removeAt(link);
    }
    return true;
}

QJsonObject Project::toJson() const
{
    QJsonArray array;
    for (const Target &target : targets)
        array.append(targetToJson(target));
    QJsonArray outside;
    for (const Dependency &dependency : dependencies)
        outside.append(dependencyToJson(dependency));
    QJsonArray switches;
    for (const Option &option : options)
        switches.append(QJsonObject{{"name", option.name},
                                    {"description", option.description},
                                    {"on", option.on},
                                    {"define", option.define}});
    return QJsonObject{
        {"formatVersion", 6},
        {"name", name},
        {"version", version},
        {"description", description},
        {"useC", useC},
        {"useCxx", useCxx},
        {"cStandard", cStandard},
        {"cxxStandard", cxxStandard},
        {"requireStandard", requireStandard},
        {"compilerExtensions", compilerExtensions},
        {"exportCompileCommands", exportCompileCommands},
        {"addComments", addComments},
        {"writePresets", writePresets},
        {"minimumCMake", minimumCMake},
        {"targets", array},
        {"dependencies", outside},
        {"options", switches},
        {"package", package},
        {"packageFolders", QJsonArray::fromStringList(packageFolders)},
        {"packageFiles", QJsonArray::fromStringList(packageFiles)},
        {"keptBefore", keptBefore},
        {"keptSetup", keptSetup},
        {"keptAfter", keptAfter},
    };
}

Project Project::fromJson(const QJsonObject &j)
{
    Project p;
    p.name = j.value("name").toString(p.name);
    p.version = j.value("version").toString(p.version);
    p.description = j.value("description").toString();
    p.useC = j.value("useC").toBool(p.useC);
    p.useCxx = j.value("useCxx").toBool(p.useCxx);
    p.cStandard = j.value("cStandard").toInt(p.cStandard);
    p.cxxStandard = j.value("cxxStandard").toInt(p.cxxStandard);
    p.requireStandard = j.value("requireStandard").toBool(p.requireStandard);
    p.compilerExtensions = j.value("compilerExtensions").toBool(p.compilerExtensions);
    p.exportCompileCommands = j.value("exportCompileCommands").toBool(p.exportCompileCommands);
    p.addComments = j.value("addComments").toBool(p.addComments);
    p.writePresets = j.value("writePresets").toBool(p.writePresets);
    p.minimumCMake = j.value("minimumCMake").toString(p.minimumCMake);
    for (const QJsonValue &value : j.value("options").toArray()) {
        const QJsonObject o = value.toObject();
        p.options.append({o.value("name").toString(), o.value("description").toString(),
                          o.value("on").toBool(), o.value("define").toBool(true)});
    }
    p.package = j.value("package").toBool();
    p.packageFolders = toStringList(j.value("packageFolders"));
    p.packageFiles = toStringList(j.value("packageFiles"));
    p.keptBefore = j.value("keptBefore").toString();
    p.keptSetup = j.value("keptSetup").toString();
    p.keptAfter = j.value("keptAfter").toString();

    for (const QJsonValue &value : j.value("dependencies").toArray()) {
        Dependency d = dependencyFromJson(value.toObject());
        while (p.indexOfDependency(d.id) >= 0)
            ++d.id;
        p.dependencies.append(d);
    }

    p.targets.clear();
    for (const QJsonValue &value : j.value("targets").toArray()) {
        Target target = targetFromJson(value.toObject(), sanitizeName(p.name));
        // Ids must be unique, also in a file edited by hand.
        while (p.indexOfTarget(target.id) >= 0)
            ++target.id;
        p.targets.append(target);
    }
    if (p.targets.isEmpty())
        p.targets.append(targetFromJson({}, sanitizeName(p.name)));
    return p;
}

bool Project::save(const QString &filePath, QString *error) const
{
    QSaveFile file(filePath);
    const QByteArray data = QJsonDocument(toJson()).toJson();
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
        if (error)
            *error = file.errorString();
        return false;
    }
    return true;
}

bool Project::load(const QString &filePath, Project *out, QString *error)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = file.errorString();
        return false;
    }
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (!doc.isObject()) {
        if (error)
            *error = QStringLiteral("The file is not valid JSON: %1").arg(parseError.errorString());
        return false;
    }
    if (doc.object().value("formatVersion").toInt(1) > 6) {
        if (error)
            *error = QStringLiteral("It was saved by a newer version of CMake Builder.");
        return false;
    }
    *out = fromJson(doc.object());
    return true;
}

Project Project::defaultsForFolder(const QString &folder)
{
    Project p;
    const QDir dir(folder);
    p.name = sanitizeName(dir.dirName());
    Target &target = p.targets.first();
    target.name = p.name;
    target.sourceMode = SourceMode::Glob; // new files need no regenerating
    if (QFileInfo(dir.filePath("include")).isDir())
        target.includeDirs << QStringLiteral("include");

    const ScanResult found = scanFolders(folder, target.sourceFolders);
    bool hasC = false, hasCxx = false;
    for (const QString &file : found.files) {
        hasC |= fileKind(file) == FileKind::CSource;
        hasCxx |= fileKind(file) == FileKind::CxxSource;
    }
    p.useC = hasC;
    p.useCxx = hasCxx || !hasC;
    return p;
}

} // namespace cmb
