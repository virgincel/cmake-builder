#include "core/Importer.h"
#include "core/CMakeFileWriter.h"
#include "core/Generator.h"
#include "core/Packages.h"
#include "core/Scanner.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMap>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace cmb {
namespace {

constexpr qint64 kMaxFileSize = 2 * 1024 * 1024;
constexpr int kMaxDepth = 16;
constexpr int kMaxValueSize = 200000; // stops variables that double themselves

// ---- Reading the CMake language ------------------------------------------------------

struct Arg {
    QString text; // escapes resolved, variables not yet expanded
    QString raw;  // exactly as written
    bool quoted = false;
    bool bracket = false;
};

struct Command {
    QString name; // lower case
    QList<Arg> args;
    qsizetype start = 0; // including the comment lines right above it
    qsizetype end = 0;
    int line = 1;
};

// Length of a bracket opening such as [[ or [==[ at "i", or 0.
int bracketOpen(const QString &s, qsizetype i)
{
    if (i >= s.size() || s.at(i) != '[')
        return 0;
    qsizetype j = i + 1;
    while (j < s.size() && s.at(j) == '=')
        ++j;
    return j < s.size() && s.at(j) == '[' ? int(j - i + 1) : 0;
}

// Skips a bracket argument or comment; returns the position after it, or -1.
qsizetype skipBracket(const QString &s, qsizetype i, int open, QString *content = nullptr)
{
    const QString close = ']' + QString(open - 2, '=') + ']';
    const qsizetype end = s.indexOf(close, i + open);
    if (end < 0)
        return -1;
    if (content)
        *content = s.mid(i + open, end - i - open);
    return end + close.size();
}

bool parse(const QString &s, QList<Command> *commands, int *errorLine)
{
    qsizetype i = 0;
    int line = 1;
    qsizetype counted = 0;
    const auto lineAt = [&](qsizetype pos) {
        line += int(QStringView(s).mid(counted, pos - counted).count('\n'));
        counted = pos;
        return line;
    };
    const auto fail = [&](qsizetype pos) {
        *errorLine = lineAt(pos);
        return false;
    };
    qsizetype commentStart = -1; // first of the comment lines directly above
    int newlines = 0;
    while (i < s.size()) {
        const QChar c = s.at(i);
        if (c == '\n') {
            if (++newlines > 1)
                commentStart = -1;
            ++i;
        } else if (c.isSpace()) {
            ++i;
        } else if (c == '#') {
            const bool ownLine = s.left(i).section('\n', -1).trimmed().isEmpty();
            if (ownLine && commentStart < 0)
                commentStart = i;
            newlines = 0;
            if (const int open = bracketOpen(s, i + 1)) {
                i = skipBracket(s, i + 1, open);
                if (i < 0)
                    return fail(s.size());
            } else {
                while (i < s.size() && s.at(i) != '\n')
                    ++i;
            }
        } else {
            Command command;
            command.start = commentStart >= 0 ? commentStart : i;
            command.line = lineAt(i);
            const qsizetype nameStart = i;
            while (i < s.size() && (s.at(i).isLetterOrNumber() || s.at(i) == '_'))
                ++i;
            command.name = s.mid(nameStart, i - nameStart).toLower();
            while (i < s.size() && (s.at(i) == ' ' || s.at(i) == '\t'))
                ++i;
            if (command.name.isEmpty() || i >= s.size() || s.at(i) != '(')
                return fail(nameStart);
            ++i;
            int depth = 1;
            while (depth > 0) {
                if (i >= s.size())
                    return fail(nameStart);
                const QChar a = s.at(i);
                if (a.isSpace() || a == ';') {
                    ++i;
                } else if (a == '#') {
                    if (const int open = bracketOpen(s, i + 1)) {
                        i = skipBracket(s, i + 1, open);
                        if (i < 0)
                            return fail(nameStart);
                    } else {
                        while (i < s.size() && s.at(i) != '\n')
                            ++i;
                    }
                } else if (a == '(' || a == ')') {
                    depth += a == '(' ? 1 : -1;
                    if (depth > 0)
                        command.args.append({QString(a), QString(a), false, false});
                    ++i;
                } else if (const int open = bracketOpen(s, i)) {
                    Arg arg;
                    arg.bracket = true;
                    const qsizetype end = skipBracket(s, i, open, &arg.text);
                    if (end < 0)
                        return fail(nameStart);
                    arg.raw = s.mid(i, end - i);
                    command.args.append(arg);
                    i = end;
                } else {
                    Arg arg;
                    arg.quoted = a == '"';
                    const qsizetype from = i;
                    if (arg.quoted)
                        ++i;
                    while (i < s.size()) {
                        const QChar ch = s.at(i);
                        if (ch == '\\' && i + 1 < s.size()) {
                            const QChar next = s.at(i + 1);
                            // \$ must stay visible so that it is not expanded later.
                            if (next == '$')
                                arg.text += QStringLiteral("\\$");
                            else if (next == 'n')
                                arg.text += '\n';
                            else if (next == 't')
                                arg.text += '\t';
                            else if (next != '\n')
                                arg.text += next;
                            i += 2;
                            continue;
                        }
                        // The old form -DNAME="a b": CMake keeps it whole, quotes and all.
                        if (!arg.quoted && ch == '"') {
                            qsizetype close = i + 1;
                            while (close < s.size() && s.at(close) != '"' && s.at(close) != '\n')
                                close += s.at(close) == '\\' ? 2 : 1;
                            if (close < s.size() && s.at(close) == '"') {
                                arg.text += s.mid(i, close + 1 - i);
                                i = close + 1;
                                continue;
                            }
                        }
                        if (arg.quoted ? ch == '"'
                                       : (ch.isSpace() || ch == '(' || ch == ')' || ch == '#'
                                          || ch == ';'))
                            break;
                        arg.text += ch;
                        ++i;
                    }
                    if (arg.quoted) {
                        if (i >= s.size())
                            return fail(nameStart);
                        ++i;
                    }
                    arg.raw = s.mid(from, i - from);
                    command.args.append(arg);
                }
            }
            command.end = i;
            commands->append(command);
            // A comment on the same line belongs to this command, not to the next one.
            qsizetype j = i;
            while (j < s.size() && (s.at(j) == ' ' || s.at(j) == '\t'))
                ++j;
            if (j < s.size() && s.at(j) == '#' && !bracketOpen(s, j + 1)) {
                while (j < s.size() && s.at(j) != '\n')
                    ++j;
                i = commands->last().end = j;
            }
            commentStart = -1;
            newlines = 0;
        }
    }
    return true;
}

// ---- Understanding it ----------------------------------------------------------------

// What has been collected about one target's files before its mode is decided.
struct Sources {
    QStringList listed;  // named one by one
    QStringList globbed; // found by file(GLOB)
    QStringList folders; // searched by file(GLOB_RECURSE)
    QMap<QString, System> folderSystem;
    bool exact = false; // a pattern the app cannot repeat, so the files are listed
};

struct Glob {
    QStringList folders;
    QStringList files;
    bool recursive = true;
};

struct Found {
    QString text; // the original commands, put back if nothing ends up using the library
    bool fetch = false;
};

// Everything that changes while reading. Copying it allows a block or a subfolder to be
// tried and then undone.
struct State {
    Project project;
    QHash<QString, QStringList> vars;
    QHash<QString, Glob> globs;
    QMap<int, Sources> sources;       // by Target::id
    QMap<int, Found> found;           // by Dependency::id
    QHash<QString, int> pkgPrefixes;  // pkg-config prefix -> Dependency::id
    QHash<QString, QString> declared; // FetchContent name (lower case) -> Dependency name
    QList<QPair<QString, QString>> definitions; // variable, the command that set it
    QStringList keptBefore, keptAfter, kept, notes;
    QSet<int> position; // targets given POSITION_INDEPENDENT_CODE
    QString runtimeOutput; // the command that put programs in build/bin
    QString packaging;     // the packaging lines the app wrote, markers included
    QStringList installPath; // the two commands that go with them near the top
    QList<QPair<int, int>> headerUses; // target id, dependency id
    // What each target links from each library: {target id, dependency id} -> names.
    QMap<QPair<int, int>, QStringList> linked;
    bool targetsSeen = false;
};

// Settings given to every target of one folder.
struct Folder {
    QString path = QStringLiteral("."); // relative to the project folder
    QStringList includes, definitions, flags, libraries;
    QList<int> targets; // ids
    Warnings warnings = Warnings::Default;
};

QString joinFlags(const QStringList &flags)
{
    QStringList out;
    for (const QString &flag : flags)
        out << (flag.contains(' ') ? '"' + flag + '"' : flag);
    return out.join(' ');
}

void addOnce(QStringList &list, const QString &value)
{
    if (!list.contains(value))
        list << value;
}

bool isKeyword(const Arg &arg, const char *word)
{
    return !arg.quoted && arg.text == QLatin1String(word);
}

bool isScope(const Arg &arg)
{
    return isKeyword(arg, "PUBLIC") || isKeyword(arg, "PRIVATE") || isKeyword(arg, "INTERFACE");
}

// Stands in the kept code for the place where a library was looked for.
QString placeholder(int dependencyId) { return QChar(1) + QString::number(dependencyId); }

class Reader {
public:
    explicit Reader(const QString &root) : m_root(QDir(root).absolutePath()) {}
    ImportResult read();

private:
    struct File {
        QString text;
        QList<Command> commands;
        QString label; // "CMakeLists.txt" or "src/CMakeLists.txt"
    };

    bool load(const QString &folder, File *file, QString *error);
    void run(const File &file, int from, int to, Folder &folder, System system, bool *failed);
    int blockEnd(const File &file, int start, int *elseAt, bool *elseIf) const;
    bool runBlock(const File &file, int start, int end, int elseAt, bool elseIf, Folder &folder);
    bool command(const File &file, const Command &c, Folder &folder, System system);
    void keep(const QString &text, const QString &what);
    QStringList &slot() { return s.targetsSeen ? s.keptAfter : s.keptBefore; }
    void found(int id, const QString &text, bool fetch)
    {
        s.found[id] = {text, fetch};
        slot() << placeholder(id);
    }
    bool optionCommand(const Command &c);
    bool customCommand(const Command &c);
    bool commandsBefore(const Command &custom, const Command &depends);
    bool commandWords(const Command &c, int from, QStringList *lines) const;
    void readPackaging();
    void finishFolder(const Folder &folder);
    void splitLibraries();
    void finish();

    bool expand(const QString &text, QString *out, int depth = 0) const;
    bool values(const Arg &arg, QStringList *out) const;
    bool values(const QList<Arg> &args, int from, QStringList *out) const;
    QString single(const Arg &arg) const;
    QString pathIn(const Folder &folder, const QString &path) const;
    int targetNamed(const QString &name) const;

    bool setCommand(const File &file, const Command &c, System system);
    bool projectCommand(const Command &c);
    bool addTarget(const Command &c, Folder &folder);
    bool addFiles(int index, const Arg &arg, Folder &folder, System system);
    bool fileGlob(const File &file, const Command &c, const Folder &folder);
    bool listCommand(const File &file, const Command &c, const Folder &folder);
    bool targetCommand(const Command &c, Folder &folder, System system);
    bool linkLibraries(const Command &c, Folder &folder, System system);
    bool linkItem(int index, const Arg &arg, const Folder &folder, System system, bool passOn);
    bool findPackage(const File &file, const Command &c, System system);
    bool pkgCheck(const File &file, const Command &c, System system);
    bool fetchDeclare(const File &file, const Command &c, System system);
    bool fetchAvailable(const Command &c);
    void use(int index, int dependency, bool passOn);
    int packageFor(const QString &item) const;

    QString textOf(const File &file, const Command &c) const
    {
        return file.text.mid(c.start, c.end - c.start).trimmed();
    }

    QString m_root;
    QString m_current; // folder whose CMakeLists.txt is being read, absolute
    State s;
    QStringList m_visited;
    bool m_cxxStandardSeen = false;
    bool m_packaged = false; // the file has the app's packaging lines
    QStringList m_folderNotes; // outlive the undoing of a subfolder
};

bool Reader::load(const QString &folder, File *file, QString *error)
{
    const QString relative = folder == "." ? QString() : folder + '/';
    file->label = relative + "CMakeLists.txt";
    QFile source(QDir(m_root).filePath(file->label));
    if (!source.open(QIODevice::ReadOnly)) {
        *error = file->label + " could not be opened.";
        return false;
    }
    if (source.size() > kMaxFileSize) {
        *error = file->label + " is too large.";
        return false;
    }
    file->text = QString::fromUtf8(source.readAll());
    file->text.replace("\r\n", "\n");
    if (file->text.startsWith(QChar(0xfeff)))
        file->text.remove(0, 1);
    int line = 0;
    if (!parse(file->text, &file->commands, &line)) {
        *error = QStringLiteral("%1 has a mistake near line %2, so CMake could not read it either.")
                     .arg(file->label)
                     .arg(line);
        return false;
    }
    // Every if() needs its endif(), and so on.
    QStringList open;
    for (const Command &c : std::as_const(file->commands)) {
        static const QStringList openers{"if", "foreach", "while", "function", "macro", "block"};
        if (openers.contains(c.name)) {
            open << "end" + c.name;
        } else if (c.name.startsWith("end") && openers.contains(c.name.mid(3))) {
            if (open.isEmpty() || open.takeLast() != c.name)
                open = {QString()};
            if (open == QStringList{QString()})
                break;
        }
    }
    if (!open.isEmpty()) {
        *error = file->label + " has an if(), loop or function that is not closed properly.";
        return false;
    }
    return true;
}

bool Reader::expand(const QString &text, QString *out, int depth) const
{
    if (depth > kMaxDepth)
        return false;
    QString result;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (c == '\\' && i + 1 < text.size() && text.at(i + 1) == '$') {
            result += '$';
            ++i;
        } else if (c == '$' && i + 1 < text.size() && text.at(i + 1) == '{') {
            // Find the matching brace, allowing ${A_${B}}.
            int level = 1;
            qsizetype j = i + 2;
            for (; j < text.size() && level > 0; ++j) {
                if (text.at(j) == '{')
                    ++level;
                else if (text.at(j) == '}')
                    --level;
            }
            QString name;
            if (level > 0 || !expand(text.mid(i + 2, j - i - 3), &name, depth + 1)
                || !s.vars.contains(name))
                return false;
            result += s.vars.value(name).join(';');
            i = j - 1;
        } else if (c == '$' && i + 1 < text.size()
                   && (text.at(i + 1) == '<' || text.mid(i + 1, 4) == "ENV{"
                       || text.mid(i + 1, 6) == "CACHE{")) {
            return false; // only CMake can work these out
        } else {
            result += c;
        }
        if (result.size() > kMaxValueSize)
            return false;
    }
    *out = result;
    return true;
}

bool Reader::values(const Arg &arg, QStringList *out) const
{
    if (arg.bracket) {
        *out << arg.text;
        return true;
    }
    QString value;
    if (!expand(arg.text, &value))
        return false;
    if (arg.quoted)
        *out << value;
    else
        *out << value.split(';', Qt::SkipEmptyParts);
    return true;
}

bool Reader::values(const QList<Arg> &args, int from, QStringList *out) const
{
    for (int i = from; i < args.size(); ++i)
        if (!values(args.at(i), out) || out->size() > 20000)
            return false;
    return true;
}

QString Reader::single(const Arg &arg) const
{
    QStringList list;
    return values(arg, &list) && list.size() == 1 ? list.first() : QString();
}

QString Reader::pathIn(const Folder &folder, const QString &path) const
{
    const QDir base(QDir(m_root).absoluteFilePath(folder.path));
    return toProjectPath(m_root, QDir::cleanPath(base.absoluteFilePath(path)));
}

int Reader::targetNamed(const QString &name) const
{
    for (int i = 0; i < s.project.targets.size(); ++i)
        if (s.project.targets.at(i).name == name)
            return i;
    return -1;
}

void Reader::keep(const QString &text, const QString &what)
{
    slot() << text;
    s.kept << what;
}

// The position of the command closing the block opened at "start", or -1.
int Reader::blockEnd(const File &file, int start, int *elseAt, bool *elseIf) const
{
    static const QHash<QString, QString> ends{{"if", "endif"},       {"foreach", "endforeach"},
                                              {"while", "endwhile"}, {"function", "endfunction"},
                                              {"macro", "endmacro"}, {"block", "endblock"}};
    const QString open = file.commands.at(start).name;
    const QString close = ends.value(open);
    if (close.isEmpty())
        return -1;
    int level = 0;
    for (int i = start; i < file.commands.size(); ++i) {
        const QString &name = file.commands.at(i).name;
        if (name == open) {
            ++level;
        } else if (name == close && --level == 0) {
            return i;
        } else if (level == 1 && open == "if") {
            if (name == "else")
                *elseAt = i;
            else if (name == "elseif")
                *elseIf = true;
        }
    }
    return -1;
}

void Reader::run(const File &file, int from, int to, Folder &folder, System system, bool *failed)
{
    for (int i = from; i < to; ++i) {
        const Command &c = file.commands.at(i);
        int elseAt = -1;
        bool elseIf = false;
        const int end = blockEnd(file, i, &elseAt, &elseIf);

        // Code this app (or an earlier import) carried over goes back as it was.
        const QString text = file.text.mid(c.start, c.end - c.start);
        if (!failed && text.startsWith(kKeptBegin)) {
            int last = i;
            qsizetype stop = -1;
            QStringList *slot = nullptr;
            for (const auto &[marker, list] :
                 {std::pair{kKeptBeforeEnd, &s.keptBefore}, std::pair{kKeptSetupEnd, &s.keptBefore},
                  std::pair{kKeptAfterEnd, &s.keptAfter}}) {
                const qsizetype at = file.text.indexOf(QLatin1String(marker), c.start);
                if (at >= 0 && (stop < 0 || at < stop)) {
                    stop = at;
                    slot = list;
                }
            }
            if (stop >= 0) {
                while (last + 1 < to && file.commands.at(last + 1).start < stop)
                    ++last;
                const qsizetype begin = file.text.indexOf('\n', c.start) + 1;
                slot->append(file.text.mid(begin, stop - begin).trimmed());
                s.kept << file.label + " line " + QString::number(c.line)
                              + ": code kept by an earlier import";
                i = last;
                continue;
            }
        }

        // The packaging lines are compared as a whole once every target is known.
        if (!failed && folder.path == "." && text.startsWith(kPackageBegin)) {
            const qsizetype stop = file.text.indexOf(QLatin1String(kPackageEnd), c.start);
            if (stop >= 0 && s.packaging.isEmpty()) {
                s.packaging = file.text.mid(c.start, stop - c.start)
                              + QLatin1String(kPackageEnd);
                while (i + 1 < to && file.commands.at(i + 1).start < stop)
                    ++i;
                continue;
            }
        }

        // add_custom_target() and add_dependencies() together mean "run this first".
        if (!failed && system == System::Any && folder.path == "." && i + 1 < to
            && c.name == "add_custom_target"
            && file.commands.at(i + 1).name == "add_dependencies"
            && commandsBefore(c, file.commands.at(i + 1))) {
            ++i;
            continue;
        }

        const State before = s;
        const Folder folderBefore = folder;
        bool handled;
        if (end >= 0)
            handled = c.name == "if" && system == System::Any
                      && runBlock(file, i, end, elseAt, elseIf, folder);
        else
            handled = command(file, c, folder, system);

        if (!handled) {
            s = before;
            folder = folderBefore;
            if (failed) {
                *failed = true;
                return;
            }
            const Command &last = file.commands.at(end >= 0 ? end : i);
            const QString whole = file.text.mid(c.start, last.end - c.start).trimmed();
            keep(whole, QStringLiteral("%1 line %2: %3()%4")
                            .arg(file.label)
                            .arg(c.line)
                            .arg(c.name, end >= 0 ? " block" : ""));
        }
        if (end >= 0)
            i = end;
    }
}

// Understands the if() blocks that stand for a system, and the few this app writes itself.
bool Reader::runBlock(const File &file, int start, int end, int elseAt, bool elseIf, Folder &folder)
{
    if (elseIf)
        return false;
    QStringList words;
    for (const Arg &arg : file.commands.at(start).args)
        words << arg.text;
    const QString test = words.join(' ');
    const auto inside = [&](const QString &name) {
        for (int i = start + 1; i < end; ++i)
            if (file.commands.at(i).name == name)
                return i;
        return -1;
    };

    // if(SWITCH) add_compile_definitions(SWITCH) endif()
    if (end - start == 2 && elseAt < 0 && folder.path == ".") {
        const Command &body = file.commands.at(start + 1);
        for (Option &option : s.project.options) {
            if (option.name == test && body.name == "add_compile_definitions"
                && body.args.size() == 1 && body.args.at(0).text == test) {
                option.define = true;
                return true;
            }
        }
    }

    if (test == "POLICY CMP0135")
        return end - start == 2 && inside("cmake_policy") >= 0;
    if (test == "NOT TARGET SQLite3::SQLite3")
        return inside("add_library") >= 0 && inside("set_property") >= 0;
    if (test == "LLVM_LINK_LLVM_DYLIB") {
        const int map = inside("llvm_map_components_to_libnames");
        if (map < 0)
            return false;
        for (Dependency &d : s.project.dependencies) {
            if (d.name != "LLVM")
                continue;
            d.components.clear();
            for (const Arg &arg : file.commands.at(map).args.mid(1))
                d.components << arg.text;
            s.found[d.id].text += '\n' + file.text
                                             .mid(file.commands.at(start).start,
                                                  file.commands.at(end).end
                                                      - file.commands.at(start).start)
                                             .trimmed();
            return true;
        }
        return false;
    }

    if (test == "MSVC") {
        // if(MSVC) warnings for Visual Studio else() the same warnings for GCC and Clang
        if (elseAt != start + 2 || end != elseAt + 2)
            return false;
        const Command &msvc = file.commands.at(start + 1), &other = file.commands.at(elseAt + 1);
        const auto flags = [this](const Command &c, int from, QStringList *out) {
            return c.args.size() > from && values(c.args, from, out);
        };
        const bool global = msvc.name == "add_compile_options";
        if (msvc.name != other.name || (!global && msvc.name != "target_compile_options"))
            return false;
        QStringList a, b;
        if (!flags(msvc, global ? 0 : 2, &a) || !flags(other, global ? 0 : 2, &b))
            return false;
        a.sort();
        b.sort();
        const bool strict = a == QStringList{"/W4", "/WX"}
                            && b == QStringList{"-Wall", "-Werror", "-Wextra", "-Wpedantic"};
        const bool more = a == QStringList{"/W4"}
                          && (b == QStringList{"-Wall", "-Wextra", "-Wpedantic"}
                              || b == QStringList{"-Wall", "-Wextra"});
        if (!strict && !more)
            return false;
        const Warnings level = strict ? Warnings::Strict : Warnings::More;
        if (global) {
            folder.warnings = level;
            return true;
        }
        const int index = targetNamed(single(msvc.args.at(0)));
        if (index < 0 || single(other.args.at(0)) != s.project.targets.at(index).name)
            return false;
        s.project.targets[index].warnings = level;
        return true;
    }

    QString plain = test;
    plain.remove('"');
    System system;
    if (plain == "WIN32" || plain == "CMAKE_SYSTEM_NAME STREQUAL Windows")
        system = System::Windows;
    else if (plain == "LINUX" || plain == "UNIX" || plain == "NOT WIN32"
             || plain == "UNIX AND NOT APPLE" || plain == "CMAKE_SYSTEM_NAME STREQUAL Linux")
        system = System::Linux;
    else
        return false;

    bool failed = false;
    run(file, start + 1, elseAt >= 0 ? elseAt : end, folder, system, &failed);
    if (!failed && elseAt >= 0) {
        if (plain != "WIN32" && plain != "LINUX" && plain != "NOT WIN32")
            return false;
        run(file, elseAt + 1, end, folder,
            system == System::Windows ? System::Linux : System::Windows, &failed);
    }
    return !failed;
}

// Returns false when the command cannot be turned into settings and must be kept as text.
bool Reader::command(const File &file, const Command &c, Folder &folder, System system)
{
    const QString &n = c.name;
    const bool top = system == System::Any;
    QStringList args;

    if (n == "option")
        return top && folder.path == "." && optionCommand(c);
    if (n == "add_custom_command")
        return top && folder.path == "." && customCommand(c);
    // The two lines near the top that belong to the packaging lines at the bottom.
    if (m_packaged && top && folder.path == ".") {
        const bool dirs = n == "include" && c.args.size() == 1
                          && c.args.at(0).text == "GNUInstallDirs";
        const bool rpath = n == "set" && c.args.size() == 2
                           && c.args.at(0).text == "CMAKE_INSTALL_RPATH"
                           && c.args.at(1).text == "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}";
        if (dirs || rpath) {
            s.installPath << textOf(file, c);
            return true;
        }
    }
    if (n == "cmake_minimum_required") {
        if (c.args.size() < 2 || !isKeyword(c.args.at(0), "VERSION"))
            return false;
        const QString version = c.args.at(1).text.section("...", 0, 0);
        static const QRegularExpression re(QStringLiteral("^\\d+\\.\\d+(\\.\\d+)?$"));
        if (!top || !re.match(version).hasMatch())
            return false;
        s.project.minimumCMake = version;
        return true;
    }
    if (n == "project")
        return top && folder.path == "." && projectCommand(c);
    if (n == "set")
        return top && setCommand(file, c, system);
    if (n == "add_executable" || n == "add_library")
        return top && addTarget(c, folder);
    if (n == "file")
        return fileGlob(file, c, folder);
    if (n == "list")
        return listCommand(file, c, folder);
    if (n == "target_sources" || n == "target_include_directories"
        || n == "target_compile_definitions" || n == "target_compile_options"
        || n == "target_compile_features" || n == "set_target_properties")
        return targetCommand(c, folder, system);
    if (n == "target_link_libraries")
        return linkLibraries(c, folder, system);
    if (n == "find_package")
        return findPackage(file, c, system);
    if (n == "pkg_check_modules")
        return pkgCheck(file, c, system);
    if (n == "include")
        return c.args.size() == 1
               && (c.args.at(0).text == "FetchContent" || c.args.at(0).text == "FindPkgConfig");
    if (n == "fetchcontent_declare")
        return fetchDeclare(file, c, system);
    if (n == "fetchcontent_makeavailable")
        return top && fetchAvailable(c);

    // Settings for every target in the folder.
    if (n == "include_directories" || n == "add_compile_definitions" || n == "add_definitions"
        || n == "add_compile_options" || n == "link_libraries") {
        const bool frozen = (n != "include_directories" && n != "link_libraries")
                            && std::any_of(c.args.begin(), c.args.end(), [](const Arg &a) {
                                   return a.text.contains("${");
                               });
        if (!top || frozen || !values(c.args, 0, &args))
            return false;
        for (const QString &arg : std::as_const(args)) {
            if (n == "include_directories") {
                if (arg == "BEFORE" || arg == "AFTER" || arg == "SYSTEM")
                    return false;
                folder.includes << pathIn(folder, arg);
            } else if (n == "add_compile_definitions") {
                folder.definitions << arg;
            } else if (n == "add_definitions") {
                if (arg.startsWith("-D") || arg.startsWith("/D"))
                    folder.definitions << arg.mid(2);
                else
                    folder.flags << arg;
            } else if (n == "add_compile_options") {
                folder.flags << arg;
            } else {
                folder.libraries << arg;
            }
        }
        return true;
    }

    if (n == "add_subdirectory") {
        if (!top || c.args.size() != 1)
            return false;
        const QString given = single(c.args.at(0));
        if (given.isEmpty())
            return false;
        Folder sub;
        sub.path = pathIn(folder, given);
        sub.libraries = folder.libraries;
        File child;
        QString error;
        if (QDir::isAbsolutePath(sub.path) || sub.path == "." || m_visited.contains(sub.path)
            || m_visited.size() > 200 || !load(sub.path, &child, &error)) {
            if (!error.isEmpty())
                m_folderNotes << error;
            return false;
        }
        m_visited << sub.path;
        const State before = s;
        const auto variables = s.vars;
        const QString here = QDir(m_root).absoluteFilePath(sub.path);
        for (const char *name : {"CMAKE_CURRENT_SOURCE_DIR", "CMAKE_CURRENT_LIST_DIR"})
            s.vars.insert(name, {here});
        run(child, 0, child.commands.size(), sub, System::Any, nullptr);
        // Kept code would break when moved up a folder, so then the whole folder stays as is.
        if (s.kept.size() != before.kept.size()) {
            const QStringList why = s.kept.mid(before.kept.size());
            s = before;
            m_folderNotes << QStringLiteral("The folder \"%1\" is left as it is, and its targets are "
                                      "not shown, because this could not be read: %2")
                           .arg(sub.path, why.mid(0, 3).join(", "));
            return false;
        }
        finishFolder(sub);
        s.vars = variables;
        s.notes << QStringLiteral("%1/CMakeLists.txt was merged into the main file. After you "
                                  "generate, it is no longer used.")
                       .arg(sub.path);
        return true;
    }
    return false;
}

bool Reader::projectCommand(const Command &c)
{
    QStringList args;
    if (!values(c.args, 0, &args) || args.isEmpty() || sanitizeName(args.first()) != args.first())
        return false;
    Project &p = s.project;
    p.name = args.takeFirst();
    p.version.clear();
    QString key;
    QStringList languages;
    for (const QString &arg : std::as_const(args)) {
        if (arg == "VERSION" || arg == "DESCRIPTION" || arg == "LANGUAGES"
            || arg == "HOMEPAGE_URL") {
            if (arg == "HOMEPAGE_URL")
                return false;
            key = arg;
        } else if (key == "VERSION") {
            p.version = arg;
        } else if (key == "DESCRIPTION") {
            p.description = arg;
        } else {
            languages << arg;
        }
    }
    if (!languages.isEmpty()) {
        p.useC = languages.removeAll("C") > 0;
        p.useCxx = languages.removeAll("CXX") > 0;
        languages.removeAll("NONE");
        if (!languages.isEmpty())
            keep("enable_language(" + languages.join(' ') + ')',
                 "the language(s) " + languages.join(", "));
    }
    s.vars.insert("PROJECT_NAME", {p.name});
    s.vars.insert("CMAKE_PROJECT_NAME", {p.name});
    s.vars.insert("PROJECT_VERSION", {p.version});
    return true;
}

bool Reader::optionCommand(const Command &c)
{
    if (c.args.size() < 2 || c.args.size() > 3)
        return false;
    static const QRegularExpression valid(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]*$"));
    Option option;
    option.name = single(c.args.at(0));
    option.define = false;
    QStringList description;
    if (!valid.match(option.name).hasMatch() || isReservedOption(option.name)
        || s.vars.contains(option.name) || !values(c.args.at(1), &description))
        return false;
    for (const Option &other : std::as_const(s.project.options))
        if (other.name == option.name)
            return false;
    option.description = description.join(';');
    if (c.args.size() == 3) {
        const QString value = c.args.at(2).text.toUpper();
        if (value == "ON" || value == "TRUE")
            option.on = true;
        else if (value != "OFF" && value != "FALSE")
            return false;
    }
    s.project.options.append(option);
    return true;
}

// "COMMAND words... WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} VERBATIM", from "from".
bool Reader::commandWords(const Command &c, int from, QStringList *lines) const
{
    const int end = c.args.size() - 3;
    if (end <= from || !isKeyword(c.args.at(end), "WORKING_DIRECTORY")
        || c.args.at(end + 1).text != "${CMAKE_CURRENT_SOURCE_DIR}"
        || !isKeyword(c.args.at(end + 2), "VERBATIM") || !isKeyword(c.args.at(from), "COMMAND"))
        return false;
    static const QStringList keywords{"DEPENDS",  "BYPRODUCTS", "COMMENT",      "SOURCES",
                                      "DEPFILE",  "JOB_POOL",   "USES_TERMINAL", "COMMAND_EXPAND_LISTS",
                                      "ARGS",     "OUTPUT",     "ALL",          "MAIN_DEPENDENCY"};
    QStringList words;
    const auto flush = [&] {
        QStringList quoted;
        for (QString word : std::as_const(words)) {
            const bool spaced = word.contains(' ') || word.contains('\t');
            word.replace('"', "\"\"\"");
            quoted << (spaced ? '"' + word + '"' : word);
        }
        const QString line = quoted.join(' ');
        // Only kept as a setting when the app would write exactly these words again.
        if (words.isEmpty() || QProcess::splitCommand(line) != words)
            return false;
        *lines << line;
        words.clear();
        return true;
    };
    for (int i = from + 1; i < end; ++i) {
        const Arg &a = c.args.at(i);
        if (isKeyword(a, "COMMAND")) {
            if (!flush())
                return false;
        } else if (a.bracket || a.text.contains("\\$") || a.text.contains(';')
                   || (!a.quoted && keywords.contains(a.text))) {
            return false;
        } else {
            words << a.text;
        }
    }
    return flush();
}

bool Reader::customCommand(const Command &c)
{
    if (c.args.size() < 3 || !isKeyword(c.args.at(0), "TARGET")
        || !isKeyword(c.args.at(2), "POST_BUILD"))
        return false;
    const int index = targetNamed(single(c.args.at(1)));
    if (index < 0)
        return false;
    Target &t = s.project.targets[index];
    QStringList lines;
    if (t.type == TargetType::HeaderOnly || !t.afterBuild.isEmpty()
        || !commandWords(c, 3, &lines))
        return false;
    t.afterBuild = lines;
    return true;
}

bool Reader::commandsBefore(const Command &custom, const Command &depends)
{
    if (custom.args.isEmpty() || depends.args.size() != 2)
        return false;
    const int index = targetNamed(single(depends.args.at(0)));
    if (index < 0)
        return false;
    Target &t = s.project.targets[index];
    const QString step = t.name + "_before";
    QStringList lines;
    if (t.type == TargetType::HeaderOnly || !t.beforeBuild.isEmpty()
        || custom.args.at(0).text != step || depends.args.at(1).text != step
        || !commandWords(custom, 1, &lines))
        return false;
    t.beforeBuild = lines;
    return true;
}

// Turns the packaging lines back into settings, but only if those settings would write the
// same lines again. Edited ones stay as they are.
void Reader::readPackaging()
{
    Project &p = s.project;
    if (!s.packaging.isEmpty()) {
        Project trial = p;
        trial.package = true;
        QList<Command> commands;
        int line = 0;
        QStringList names;
        bool programs = false;
        if (parse(s.packaging, &commands, &line)) {
            for (const Command &c : std::as_const(commands)) {
                if (c.name != "install" || c.args.size() < 2)
                    continue;
                if (isKeyword(c.args.at(0), "TARGETS")) {
                    for (int i = 1; i < c.args.size() && !isKeyword(c.args.at(i), "RUNTIME"); ++i)
                        names << c.args.at(i).text;
                } else if (isKeyword(c.args.at(0), "DIRECTORY")) {
                    if (c.args.size() == 4) // the headers have more words than this
                        trial.packageFolders << c.args.at(1).text;
                } else if (isKeyword(c.args.at(0), "FILES")) {
                    for (int i = 1;
                         i < c.args.size() && !isKeyword(c.args.at(i), "DESTINATION"); ++i)
                        trial.packageFiles << c.args.at(i).text;
                }
            }
        }
        for (const Target &t : std::as_const(trial.targets))
            programs |= t.type == TargetType::Executable && names.contains(t.name);
        for (Target &t : trial.targets)
            if (t.type == TargetType::Executable || t.type == TargetType::SharedLibrary
                || (!programs && t.type == TargetType::StaticLibrary))
                t.inPackage = names.contains(t.name);

        const auto commandsOnly = [](const QString &text) {
            QStringList lines;
            const QStringList all = text.split('\n');
            for (const QString &l : all)
                if (!l.trimmed().isEmpty() && !l.trimmed().startsWith('#'))
                    lines << l.trimmed();
            return lines;
        };
        if (commandsOnly(packagingSection(trial)) == commandsOnly(s.packaging)) {
            p = trial;
            return;
        }
    }
    // Not recognised: everything goes back where it was, as written.
    if (!s.installPath.isEmpty()) {
        s.keptBefore << s.installPath;
        s.kept << "the install path settings";
    }
    if (!s.packaging.isEmpty()) {
        const QStringList lines = s.packaging.split('\n');
        s.keptAfter << lines.mid(1, lines.size() - 2).join('\n').trimmed();
        s.kept << "packaging lines that were changed by hand";
    }
}

bool Reader::setCommand(const File &file, const Command &c, System)
{
    if (c.args.isEmpty())
        return false;
    const QString name = single(c.args.at(0));
    if (name == "CMAKE_RUNTIME_OUTPUT_DIRECTORY" && c.args.size() == 2
        && c.args.at(1).text == "${CMAKE_BINARY_DIR}/bin") {
        s.runtimeOutput = textOf(file, c);
        return true;
    }
    QStringList value;
    if (name.isEmpty() || !values(c.args, 1, &value)) {
        s.vars.remove(name);
        return false;
    }
    const bool special = value.contains("CACHE") || value.contains("PARENT_SCOPE");
    if (special) {
        s.vars.insert(name, value.mid(0, qMax(0, int(value.indexOf("CACHE")))));
        return false;
    }
    s.vars.insert(name, value);
    Project &p = s.project;
    const QString v = value.join(';');
    const bool on = QStringList{"ON", "TRUE", "YES", "1"}.contains(v.toUpper());
    const bool off = QStringList{"OFF", "FALSE", "NO", "0"}.contains(v.toUpper());

    static const QRegularExpression standard(
        QStringLiteral("^CMAKE_(C|CXX)_(STANDARD|STANDARD_REQUIRED|EXTENSIONS)$"));
    const auto match = standard.match(name);
    if (match.hasMatch()) {
        if (match.captured(2) == "STANDARD") {
            const bool cxx = match.captured(1) == "CXX";
            const QList<int> known = cxx ? QList<int>{11, 14, 17, 20, 23, 26}
                                         : QList<int>{90, 99, 11, 17, 23};
            if (!known.contains(v.toInt()))
                return false;
            (cxx ? p.cxxStandard : p.cStandard) = v.toInt();
            m_cxxStandardSeen |= cxx;
            return true;
        }
        if (!on && !off)
            return false;
        (match.captured(2) == "EXTENSIONS" ? p.compilerExtensions : p.requireStandard) = on;
        return true;
    }
    if (name == "CMAKE_EXPORT_COMPILE_COMMANDS" && (on || off)) {
        p.exportCompileCommands = on;
        return true;
    }
    if (name == "CMAKE_POSITION_INDEPENDENT_CODE" && on) {
        for (const Found &found : std::as_const(s.found))
            if (found.fetch)
                return true; // the generator adds this itself where it is needed
    }
    // Other CMake settings change how things are built, so they stay as written.
    if (name.startsWith("CMAKE_") || name.startsWith("BUILD_"))
        return false;
    s.definitions.append({name, textOf(file, c)});
    return true;
}

bool Reader::addTarget(const Command &c, Folder &folder)
{
    if (c.args.isEmpty())
        return false;
    const QString name = single(c.args.at(0));
    static const QRegularExpression valid(QStringLiteral("^[A-Za-z0-9_.+-]+$"));
    if (!valid.match(name).hasMatch() || targetNamed(name) >= 0)
        return false;

    Target target;
    target.name = name;
    target.sourceFolders.clear();
    const bool library = c.name == "add_library";
    target.type = library ? TargetType::StaticLibrary : TargetType::Executable;
    QStringList properties;
    int first = 1;
    for (; first < c.args.size(); ++first) {
        const Arg &a = c.args.at(first);
        if (library && isKeyword(a, "STATIC"))
            target.type = TargetType::StaticLibrary;
        else if (library && isKeyword(a, "SHARED"))
            target.type = TargetType::SharedLibrary;
        else if (library && isKeyword(a, "INTERFACE"))
            target.type = TargetType::HeaderOnly;
        else if (!library && isKeyword(a, "WIN32"))
            properties << "WIN32_EXECUTABLE";
        else if (!library && isKeyword(a, "MACOSX_BUNDLE"))
            properties << "MACOSX_BUNDLE";
        else if (isKeyword(a, "EXCLUDE_FROM_ALL"))
            properties << "EXCLUDE_FROM_ALL";
        else if (isKeyword(a, "OBJECT") || isKeyword(a, "MODULE") || isKeyword(a, "ALIAS")
                 || isKeyword(a, "IMPORTED"))
            return false;
        else
            break;
    }
    if (library && first == 1)
        s.notes << QStringLiteral("\"%1\" did not say what kind of library it is; it is now a "
                                  "static library.")
                       .arg(name);

    for (const Target &other : std::as_const(s.project.targets))
        target.id = qMax(target.id, other.id + 1);
    s.project.targets.append(target);
    const int index = s.project.targets.size() - 1;
    s.sources[target.id] = {};
    for (int i = first; i < c.args.size(); ++i)
        if (!addFiles(index, c.args.at(i), folder, System::Any))
            return false;
    folder.targets << target.id;
    s.targetsSeen = true;
    for (const QString &property : std::as_const(properties))
        keep(QStringLiteral("set_target_properties(%1 PROPERTIES %2 ON)").arg(name, property),
             property + " of " + name);
    for (const QString &item : std::as_const(folder.libraries))
        if (!linkItem(index, {item, cmakeArg(item), false, false}, folder, System::Any, false))
            keep(QStringLiteral("target_link_libraries(%1 PRIVATE %2)").arg(name, cmakeArg(item)),
                 "linking " + item);
    return true;
}

// One argument of add_executable() or target_sources().
bool Reader::addFiles(int index, const Arg &arg, Folder &folder, System system)
{
    const int id = s.project.targets.at(index).id;
    static const QRegularExpression variable(QStringLiteral("^\\$\\{([A-Za-z0-9_]+)\\}$"));
    const auto match = variable.match(arg.text);
    if (match.hasMatch() && s.globs.contains(match.captured(1))) {
        const Glob glob = s.globs.value(match.captured(1));
        Sources &sources = s.sources[id];
        for (const QString &file : glob.files) {
            addOnce(sources.globbed, file);
        }
        sources.exact |= !glob.recursive;
        for (const QString &path : glob.folders) {
            addOnce(sources.folders, path);
            if (system != System::Any)
                sources.folderSystem.insert(path, system);
        }
        return true;
    }
    QStringList files;
    if (!values(arg, &files))
        return false;
    for (const QString &file : std::as_const(files)) {
        if (isScope(arg) || file == "FILE_SET")
            return false;
        const QString path = pathIn(folder, file);
        // Generated or missing files are CMake's business, not something to list here.
        if (fileKind(path) == FileKind::Other
            || !QFileInfo(QDir(m_root).absoluteFilePath(path)).isFile())
            return false;
        addOnce(s.sources[id].listed, path);
        if (system != System::Any)
            s.project.targets[index].onlyOn.insert(path, system);
    }
    return true;
}

bool Reader::fileGlob(const File &file, const Command &c, const Folder &folder)
{
    if (c.args.size() < 3)
        return false;
    const QString mode = c.args.at(0).text;
    if (mode != "GLOB" && mode != "GLOB_RECURSE")
        return false;
    const QString variable = single(c.args.at(1));
    Glob glob;
    glob.recursive = mode == "GLOB_RECURSE";
    QDir base(QDir(m_root).absoluteFilePath(folder.path));
    QSet<QString> files;
    int visited = 0;
    for (int i = 2; i < c.args.size(); ++i) {
        const Arg &a = c.args.at(i);
        if (isKeyword(a, "CONFIGURE_DEPENDS"))
            continue;
        if (isKeyword(a, "RELATIVE")) {
            ++i;
            continue;
        }
        QStringList patterns;
        if (variable.isEmpty() || !values(a, &patterns))
            return false;
        for (const QString &pattern : std::as_const(patterns)) {
            static const QRegularExpression literal(QStringLiteral("\\[([*?\\[])\\]"));
            QString directory = pattern.contains('/') ? pattern.section('/', 0, -2) : ".";
            directory.replace(literal, "\\1");
            const QString name = pattern.section('/', -1);
            const QString path = pathIn(folder, directory);
            // Only source files can be picked, and only inside plain folder names.
            if (directory.contains('*') || directory.contains('?')
                || fileKind(name) == FileKind::Other)
                return false;
            addOnce(glob.folders, path);
            // A name such as test_*.cpp cannot be repeated by the app.
            if (!name.startsWith("*."))
                glob.recursive = false;
            const QRegularExpression wanted(QRegularExpression::anchoredPattern(
                QRegularExpression::wildcardToRegularExpression(
                    name, QRegularExpression::UnanchoredWildcardConversion)));
            const QString absolute = QDir(m_root).absoluteFilePath(path);
            if (!QFileInfo(absolute).isDir())
                continue;
            QDirIterator it(absolute, QDir::Files,
                            mode == "GLOB_RECURSE" ? QDirIterator::Subdirectories
                                                   : QDirIterator::NoIteratorFlags);
            while (it.hasNext()) {
                const QString found = it.next();
                if (++visited > kMaxScannedEntries)
                    return false;
                if (!wanted.match(it.fileName()).hasMatch())
                    continue;
                const QString relative = toProjectPath(m_root, found);
                bool ignored = false;
                const QStringList parts = relative.split('/');
                for (int k = 0; k + 1 < parts.size(); ++k)
                    ignored |= parts.at(k) != ".." && isIgnoredFolderName(parts.at(k));
                if (!ignored)
                    files.insert(relative);
            }
        }
    }
    // GLOB without subfolders gives the same result as GLOB_RECURSE when there are none.
    if (mode == "GLOB") {
        for (const QString &path : std::as_const(glob.folders)) {
            const QStringList all = scanFolders(m_root, {path}).files;
            for (const QString &found : all)
                if (found.section('/', 0, -2) != (path == "." ? QString() : path)) {
                    glob.recursive = false;
                    break;
                }
        }
        glob.recursive |= glob.folders.isEmpty();
    }
    glob.files = QStringList(files.cbegin(), files.cend());
    glob.files.sort();
    s.globs.insert(variable, glob);
    QStringList absolute;
    for (const QString &f : std::as_const(glob.files))
        absolute << QDir(m_root).absoluteFilePath(f);
    s.vars.insert(variable, absolute);
    s.definitions.append({variable, textOf(file, c)});
    return true;
}

bool Reader::listCommand(const File &file, const Command &c, const Folder &folder)
{
    if (c.args.size() < 3)
        return false;
    const QString action = c.args.at(0).text;
    const QString variable = single(c.args.at(1));
    QStringList args;
    if (variable.isEmpty() || !values(c.args, 2, &args))
        return false;

    if (s.globs.contains(variable)) {
        Glob &glob = s.globs[variable];
        if (action == "FILTER" && args.size() == 3 && args.at(0) == "EXCLUDE"
            && args.at(1) == "REGEX") {
            const QRegularExpression re(args.at(2));
            if (!re.isValid())
                return false;
            glob.files.removeIf([&re](const QString &f) { return re.match(f).hasMatch(); });
        } else if (action == "REMOVE_ITEM") {
            for (const QString &item : std::as_const(args))
                glob.files.removeAll(pathIn(folder, item));
        } else {
            return false;
        }
        QStringList absolute;
        for (const QString &f : std::as_const(glob.files))
            absolute << QDir(m_root).absoluteFilePath(f);
        s.vars.insert(variable, absolute);
    } else if (action == "APPEND") {
        s.vars[variable] << args;
        if (s.vars.value(variable).size() > 20000)
            return false;
    } else if (action == "REMOVE_ITEM" && s.vars.contains(variable)) {
        for (const QString &item : std::as_const(args))
            s.vars[variable].removeAll(item);
    } else {
        return false;
    }
    s.definitions.append({variable, textOf(file, c)});
    return true;
}

bool Reader::targetCommand(const Command &c, Folder &folder, System system)
{
    if (c.args.size() < 2)
        return false;
    const int index = targetNamed(single(c.args.at(0)));
    if (index < 0)
        return false;
    Target &t = s.project.targets[index];
    const bool headerOnly = t.type == TargetType::HeaderOnly;
    const bool library = t.type != TargetType::Executable;

    if (c.name == "set_target_properties") {
        QStringList args;
        if (system != System::Any || !values(c.args, 1, &args) || args.size() != 3
            || args.at(0) != "PROPERTIES" || args.at(2).toUpper() != "ON")
            return false;
        if (args.at(1) == "WINDOWS_EXPORT_ALL_SYMBOLS" && t.type == TargetType::SharedLibrary)
            return true;
        if (args.at(1) == "POSITION_INDEPENDENT_CODE" && t.type == TargetType::StaticLibrary) {
            s.position.insert(t.id);
            return true;
        }
        return false;
    }

    QString scope;
    for (int i = 1; i < c.args.size(); ++i) {
        const Arg &a = c.args.at(i);
        if (isScope(a)) {
            scope = a.text;
            continue;
        }
        if (scope.isEmpty())
            return false;
        // Definitions and flags the app writes are not handed on to other targets.
        const bool handedOn = library && !headerOnly && scope != "PRIVATE";

        if (c.name == "target_sources") {
            if (handedOn || headerOnly || !addFiles(index, a, folder, system))
                return false;
        } else if (c.name == "target_compile_features") {
            static const QRegularExpression re(QStringLiteral("^(c|cxx)_std_(\\d\\d)$"));
            const auto match = re.match(a.text);
            if (!match.hasMatch() || system != System::Any)
                return false;
            const int value = match.captured(2).toInt();
            if (match.captured(1) == "c")
                s.project.cStandard = value;
            else
                s.project.cxxStandard = m_cxxStandardSeen ? qMax(s.project.cxxStandard, value)
                                                          : value;
            m_cxxStandardSeen |= match.captured(1) == "cxx";
        } else if (c.name == "target_include_directories") {
            // Headers of an outside library, such as ${LLVM_INCLUDE_DIRS}.
            static const QRegularExpression re(
                QStringLiteral("^\\$\\{([A-Za-z0-9_]+?)_INCLUDE_DIRS?\\}$"));
            const auto match = re.match(a.text);
            const int dependency = match.hasMatch() ? packageFor(match.captured(1)) : -1;
            if (dependency >= 0) {
                addOnce(s.project.dependencies[dependency].includeDirs, a.text);
                s.headerUses.append({t.id, s.project.dependencies.at(dependency).id});
                continue;
            }
            QStringList dirs;
            if (system != System::Any || isKeyword(a, "SYSTEM") || isKeyword(a, "BEFORE")
                || isKeyword(a, "AFTER") || !values(a, &dirs))
                return false;
            for (const QString &dir : std::as_const(dirs))
                addOnce(t.includeDirs, pathIn(folder, dir));
        } else {
            QStringList items;
            if (handedOn || a.text.contains("${") || !values(a, &items))
                return false;
            SystemSettings &settings = system == System::Windows ? t.onWindows : t.onLinux;
            for (QString item : std::as_const(items)) {
                if (c.name == "target_compile_definitions") {
                    if (item.startsWith("-D"))
                        item = item.mid(2);
                    addOnce(system == System::Any ? t.definitions : settings.definitions, item);
                } else {
                    if (headerOnly || item.startsWith("SHELL:"))
                        return false;
                    QString &flags = system == System::Any ? t.compileFlags
                                                           : settings.compileFlags;
                    flags += (flags.isEmpty() ? "" : " ") + joinFlags({item});
                }
            }
        }
    }
    return true;
}

// The dependency that provides a CMake target or variable of this name, or -1.
int Reader::packageFor(const QString &item) const
{
    const QString wanted = item.section("::", 0, 0);
    const QList<Dependency> &list = s.project.dependencies;
    for (int i = 0; i < list.size(); ++i) {
        const Dependency &d = list.at(i);
        if (d.kind != DependencyKind::Package && d.kind != DependencyKind::Fetch)
            continue;
        if (d.name.compare(wanted, Qt::CaseInsensitive) == 0)
            return i;
        // Some libraries are called something else than their package (glfw3, SQLite3).
        for (const CatalogEntry &entry : libraryCatalog()) {
            const Dependency &known
                = d.kind == DependencyKind::Fetch ? entry.download : entry.installed;
            if (known.name == d.name && known.targets.contains(item))
                return i;
        }
    }
    return -1;
}

void Reader::use(int index, int dependency, bool passOn)
{
    const int id = s.project.dependencies.at(dependency).id;
    Target &t = s.project.targets[index];
    const int existing = t.useIndex(id);
    if (existing < 0)
        t.uses.append({id, passOn});
    else
        t.uses[existing].passOn |= passOn;
}

bool Reader::linkItem(int index, const Arg &arg, const Folder &folder, System system, bool passOn)
{
    Target &t = s.project.targets[index];
    static const QRegularExpression variable(
        QStringLiteral("^\\$\\{([A-Za-z0-9_]+?)_(LIBRARIES|LIBS|LIBRARY)\\}$"));
    const auto match = variable.match(arg.text);
    if (match.hasMatch() && !s.vars.contains(arg.text.mid(2, arg.text.size() - 3))) {
        const int d = packageFor(match.captured(1));
        if (d < 0 || s.project.dependencies.at(d).system != system)
            return false;
        addOnce(s.project.dependencies[d].libraries, arg.text);
        addOnce(s.linked[{t.id, s.project.dependencies.at(d).id}], arg.text);
        use(index, d, passOn);
        return true;
    }

    QStringList items;
    if (!values(arg, &items))
        return false;
    for (const QString &item : std::as_const(items)) {
        const int other = targetNamed(item);
        if (other >= 0) {
            if (other == index || system != System::Any
                || s.project.targets.at(other).type == TargetType::Executable)
                return false;
            const int id = s.project.targets.at(other).id;
            if (t.linkIndex(id) < 0)
                t.links.append({id, passOn});
            continue;
        }
        if (item.startsWith("PkgConfig::")) {
            const int d = s.project.indexOfDependency(s.pkgPrefixes.value(item.mid(11), -1));
            if (d < 0 || s.project.dependencies.at(d).system != system)
                return false;
            use(index, d, passOn);
            continue;
        }
        const int d = packageFor(item);
        if (d >= 0) {
            Dependency &dependency = s.project.dependencies[d];
            if (dependency.system != system)
                return false;
            addOnce(dependency.targets, item);
            addOnce(s.linked[{t.id, dependency.id}], item);
            use(index, d, passOn);
            continue;
        }
        // A plain system library or a library file.
        static const QRegularExpression plain(QStringLiteral("^[A-Za-z0-9_+.-]+$"));
        const bool isFile = item.contains('/')
                            || item.endsWith(".a") || item.endsWith(".lib")
                            || item.endsWith(".so");
        static const QStringList systemLibraries{
            "m",       "dl",      "rt",       "pthread",  "stdc++fs", "atomic",  "util",
            "ws2_32",  "winmm",   "user32",   "gdi32",    "shell32",  "ole32",   "oleaut32",
            "uuid",    "advapi32", "comdlg32", "opengl32", "glu32",    "version", "setupapi",
            "imm32",   "bcrypt",  "crypt32",  "shlwapi",  "dbghelp",  "psapi",   "iphlpapi",
            "X11",     "GL",      "GLU"};
        QString value = item;
        if (isFile) {
            value = pathIn(folder, item);
            if (!QFileInfo(QDir(m_root).absoluteFilePath(value)).isFile())
                return false;
            // The generator only treats text with a slash or a library ending as a file.
            if (!value.contains('/'))
                value = "./" + value;
        } else if (!plain.match(item).hasMatch() || !systemLibraries.contains(item)) {
            return false;
        }
        if (system != System::Any) {
            SystemSettings &settings = system == System::Windows ? t.onWindows : t.onLinux;
            addOnce(settings.libraries, value);
            continue;
        }
        const QString name
            = sanitizeName(isFile ? QFileInfo(value).completeBaseName() : value);
        int found = -1;
        for (int i = 0; i < s.project.dependencies.size(); ++i)
            if (s.project.dependencies.at(i).kind == DependencyKind::Manual
                && s.project.dependencies.at(i).libraries == QStringList{value})
                found = i;
        if (found < 0) {
            Dependency manual;
            manual.kind = DependencyKind::Manual;
            manual.name = name;
            manual.libraries = {value};
            found = s.project.addDependency(manual);
        }
        use(index, found, passOn);
    }
    return true;
}

bool Reader::linkLibraries(const Command &c, Folder &folder, System system)
{
    if (c.args.size() < 2)
        return true;
    const int index = targetNamed(single(c.args.at(0)));
    if (index < 0)
        return false;
    const Target t = s.project.targets.at(index);
    const bool library = t.type != TargetType::Executable;
    QString scope; // empty: the old form without PUBLIC or PRIVATE, which hands things on
    bool mapped = false;
    QList<Arg> unknown;
    QStringList scopes;
    for (int i = 1; i < c.args.size(); ++i) {
        const Arg &a = c.args.at(i);
        if (isScope(a)) {
            scope = a.text;
            continue;
        }
        // These words apply to the item after them.
        if (isKeyword(a, "debug") || isKeyword(a, "optimized") || isKeyword(a, "general"))
            return false;
        const State before = s;
        if (linkItem(index, a, folder, system, library && scope != "PRIVATE")) {
            mapped = true;
        } else {
            s = before;
            unknown << a;
            scopes << (!scope.isEmpty() ? scope : library ? "PUBLIC" : "PRIVATE");
        }
    }
    if (unknown.isEmpty())
        return true;
    if (!mapped || system != System::Any)
        return false; // keep the command as it is written
    QStringList items;
    for (int i = 0; i < unknown.size(); ++i)
        items << scopes.at(i) + ' ' + unknown.at(i).raw;
    QStringList names;
    for (const Arg &a : std::as_const(unknown))
        names << a.text;
    keep("target_link_libraries(" + t.name + ' ' + items.join(' ') + ')',
         QStringLiteral("linking %1 to %2").arg(names.join(", "), t.name));
    return true;
}

bool Reader::findPackage(const File &file, const Command &c, System system)
{
    QStringList args;
    if (!values(c.args, 0, &args) || args.isEmpty())
        return false;
    if (args.first() == "PkgConfig")
        return true;
    Dependency d;
    d.name = args.takeFirst();
    d.system = system;
    static const QRegularExpression version(QStringLiteral("^\\d+(\\.\\d+){0,3}$"));
    if (!args.isEmpty() && version.match(args.first()).hasMatch())
        d.version = args.takeFirst();
    bool required = false, components = false;
    for (const QString &arg : std::as_const(args)) {
        if (arg == "REQUIRED") {
            required = true;
        } else if (arg == "COMPONENTS") {
            components = true;
        } else if (arg == "CONFIG" && d.name == "LLVM") {
            components = false;
        } else if (components || (required && arg != arg.toUpper())) {
            d.components << arg;
        } else {
            return false;
        }
    }
    // The app writes every find_package() as REQUIRED, so optional ones stay as they are.
    if (!required)
        return false;
    for (const Dependency &other : std::as_const(s.project.dependencies))
        if (other.kind == DependencyKind::Package && other.name == d.name)
            return false;
    const int index = s.project.addDependency(d);
    const int id = s.project.dependencies.at(index).id;
    found(id, textOf(file, c), false);
    s.vars.insert(d.name + "_FOUND", {"TRUE"});
    return true;
}

bool Reader::pkgCheck(const File &file, const Command &c, System system)
{
    QStringList args;
    if (!values(c.args, 0, &args) || args.size() != 4 || args.at(1) != "REQUIRED"
        || args.at(2) != "IMPORTED_TARGET")
        return false;
    Dependency d;
    d.kind = DependencyKind::PkgConfig;
    d.system = system;
    d.name = args.at(3).section(">=", 0, 0);
    d.version = args.at(3).section(">=", 1);
    if (args.at(0) != pkgPrefix(d.name))
        return false;
    const int index = s.project.addDependency(d);
    const int id = s.project.dependencies.at(index).id;
    found(id, "find_package(PkgConfig REQUIRED)\n" + textOf(file, c), false);
    s.pkgPrefixes.insert(args.at(0), id);
    return true;
}

bool Reader::fetchDeclare(const File &file, const Command &c, System system)
{
    QStringList args;
    if (!values(c.args, 0, &args) || args.size() < 3)
        return false;
    Dependency d;
    d.kind = DependencyKind::Fetch;
    d.system = system;
    d.name = args.takeFirst();
    for (int i = 0; i + 1 < args.size(); i += 2) {
        if (args.at(i) == "GIT_REPOSITORY" || args.at(i) == "URL")
            d.url = args.at(i + 1);
        else if (args.at(i) == "GIT_TAG")
            d.tag = args.at(i + 1);
        else if (args.at(i) != "GIT_SHALLOW")
            return false;
    }
    if (args.size() % 2 != 0 || d.url.isEmpty())
        return false;
    const int index = s.project.addDependency(d);
    const int id = s.project.dependencies.at(index).id;
    found(id, textOf(file, c) + "\nFetchContent_MakeAvailable(" + cmakeArg(d.name) + ')', true);
    s.declared.insert(d.name.toLower(), d.name);
    return true;
}

bool Reader::fetchAvailable(const Command &c)
{
    QStringList names, others;
    if (!values(c.args, 0, &names))
        return false;
    for (const QString &name : std::as_const(names))
        if (!s.declared.contains(name.toLower()))
            others << name;
    if (others.size() == names.size())
        return false;
    if (!others.isEmpty())
        keep("FetchContent_MakeAvailable(" + others.join(' ') + ')',
             "downloading " + others.join(", "));
    return true;
}

void Reader::finishFolder(const Folder &folder)
{
    for (const int id : folder.targets) {
        const int i = s.project.indexOfTarget(id);
        if (i < 0)
            continue;
        Target &t = s.project.targets[i];
        for (const QString &dir : folder.includes)
            addOnce(t.includeDirs, dir);
        for (const QString &definition : folder.definitions)
            addOnce(t.definitions, definition);
        if (!folder.flags.isEmpty() && t.type != TargetType::HeaderOnly)
            t.compileFlags = (joinFlags(folder.flags) + ' ' + t.compileFlags).trimmed();
        if (folder.warnings != Warnings::Default)
            t.warnings = folder.warnings;
    }
}

// A library entry says what gets linked, so targets that link different parts of one
// package (Qt6::Core here, Qt6::Widgets there) each need an entry of their own.
void Reader::splitLibraries()
{
    Project &p = s.project;
    const int count = p.dependencies.size();
    for (int d = 0; d < count; ++d) {
        const Dependency original = p.dependencies.at(d);
        QMap<QStringList, int> entries; // what is linked -> dependency id
        for (Target &t : p.targets) {
            const int use = t.useIndex(original.id);
            QStringList items = s.linked.value({t.id, original.id});
            if (use < 0 || items.isEmpty())
                continue;
            QStringList key = items;
            key.sort();
            if (!entries.contains(key)) {
                Dependency part = original;
                part.targets.clear();
                part.libraries.clear();
                for (const QString &item : std::as_const(items))
                    (item.startsWith("${") ? part.libraries : part.targets) << item;
                if (entries.isEmpty()) {
                    p.dependencies[d] = part;
                    entries.insert(key, original.id);
                } else {
                    const int added = p.addDependency(part);
                    entries.insert(key, p.dependencies.at(added).id);
                }
            }
            t.uses[use].target = entries.value(key);
        }
    }
}

void Reader::finish()
{
    Project &p = s.project;

    // Which files each target has, and how the app should keep track of them.
    for (int i = 0; i < p.targets.size(); ++i) {
        Target &t = p.targets[i];
        const Sources sources = s.sources.value(t.id);
        if (t.type == TargetType::HeaderOnly) {
            t.sourceMode = SourceMode::Manual;
            t.manualFiles = sources.listed;
            continue;
        }
        // Folder search: possible when every listed file is also found by it, or is one
        // that belongs to a single system.
        bool glob = !sources.folders.isEmpty() && !sources.exact;
        for (const QString &file : sources.listed)
            glob &= t.onlyOn.contains(file) || sources.globbed.contains(file);
        if (glob) {
            t.sourceMode = SourceMode::Glob;
            t.sourceFolders = sources.folders;
            for (auto it = sources.folderSystem.cbegin(); it != sources.folderSystem.cend(); ++it)
                t.onlyOn.insert(it.key(), it.value());
        } else {
            t.sourceMode = SourceMode::Manual;
            t.sourceFolders = {"."};
            t.manualFiles = sources.listed + sources.globbed;
            t.manualFiles.removeDuplicates();
            if (!sources.globbed.isEmpty())
                s.notes << QStringLiteral("The files of \"%1\" were found by a search the app "
                                          "cannot repeat, so they are now listed one by one. "
                                          "Add new ones on the Files page.")
                               .arg(t.name);
            for (auto it = sources.folderSystem.cbegin(); it != sources.folderSystem.cend(); ++it)
                for (const QString &file : sources.globbed)
                    if (file.startsWith(it.key() + '/'))
                        t.onlyOn.insert(file, it.value());
        }
    }
    // Files a folder search would add although the original left them out.
    for (int i = 0; i < p.targets.size(); ++i) {
        Target &t = p.targets[i];
        if (t.sourceMode != SourceMode::Glob)
            continue;
        const Sources sources = s.sources.value(t.id);
        const FileSet set = resolveTarget(p, i, m_root);
        for (const QString &file : set.sources)
            if (!sources.globbed.contains(file) && !sources.listed.contains(file))
                t.excludedFiles << file;
        if (!t.excludedFiles.isEmpty())
            s.notes << QStringLiteral("Some files in the folders of \"%1\" were not built "
                                      "before; they are unticked on the Files page.")
                           .arg(t.name);
    }

    splitLibraries();
    readPackaging();
    for (const auto &[target, dependency] : std::as_const(s.headerUses)) {
        const int i = p.indexOfTarget(target);
        const int d = p.indexOfDependency(dependency);
        if (i >= 0 && d >= 0 && p.targets.at(i).useIndex(dependency) < 0)
            use(i, d, p.targets.at(i).type != TargetType::Executable);
    }

    // Libraries nothing links would not be written by the app, so their commands stay where
    // they were. The first one that is written divides what comes before the libraries from
    // what comes after them.
    bool fetchKept = false, passed = false;
    QStringList before, setup;
    const auto restore = [&](const QString &text, QStringList &out) {
        if (!text.startsWith(QChar(1))) {
            out << text;
            return;
        }
        const int id = text.mid(1).toInt();
        const int i = p.indexOfDependency(id);
        if (i < 0)
            return;
        if (p.isUsed(id)) {
            passed = true;
            return;
        }
        const Found entry = s.found.value(id);
        out << entry.text;
        fetchKept |= entry.fetch;
        s.kept << "finding " + p.dependencies.at(i).name;
        p.removeDependency(i);
    };
    for (const QString &text : std::as_const(s.keptBefore))
        restore(text, passed ? setup : before);
    QStringList after;
    for (const QString &text : std::as_const(s.keptAfter))
        restore(text, after);
    s.keptBefore = before;
    s.keptAfter = after;

    // Variables that kept code still reads need the commands that set them.
    QStringList needed;
    QSet<int> taken;
    for (bool more = true; more;) {
        more = false;
        const QString all = (needed + s.keptBefore + setup + s.keptAfter).join('\n');
        for (int i = s.definitions.size() - 1; i >= 0; --i) {
            const auto &[variable, text] = s.definitions.at(i);
            if (taken.contains(i)
                || !all.contains(QRegularExpression(
                    "(?<![A-Za-z0-9_])" + QRegularExpression::escape(variable)
                    + "(?![A-Za-z0-9_])")))
                continue;
            taken.insert(i);
            more = true;
        }
        needed.clear();
        QList<int> order(taken.cbegin(), taken.cend());
        std::sort(order.begin(), order.end());
        for (const int i : std::as_const(order))
            needed << s.definitions.at(i).second;
    }
    s.keptBefore = needed + s.keptBefore;

    bool downloads = fetchKept;
    for (const QString &text : std::as_const(s.keptBefore))
        downloads |= text.contains("FetchContent_", Qt::CaseInsensitive);
    for (const QString &text : setup + s.keptAfter)
        downloads |= text.contains("FetchContent_", Qt::CaseInsensitive);
    if (downloads)
        s.keptBefore.prepend("include(FetchContent)");

    // The app writes these two itself when a shared library calls for them.
    bool shared = false, program = false;
    for (const Target &t : std::as_const(p.targets)) {
        shared |= t.type == TargetType::SharedLibrary;
        program |= t.type == TargetType::Executable;
    }
    if (!s.runtimeOutput.isEmpty() && !(shared && program))
        s.keptBefore << s.runtimeOutput;
    for (const int id : std::as_const(s.position)) {
        bool inside = false;
        for (const Target &t : std::as_const(p.targets))
            inside |= t.type == TargetType::SharedLibrary && t.linkIndex(id) >= 0;
        const int i = p.indexOfTarget(id);
        if (!inside && i >= 0)
            s.keptAfter << "set_target_properties(" + p.targets.at(i).name
                               + " PROPERTIES POSITION_INDEPENDENT_CODE ON)";
    }

    // CMake refuses a file that mixes target_link_libraries() with and without PUBLIC or
    // PRIVATE, and the app always writes them. PUBLIC means the same as leaving it out.
    static const QRegularExpression plainLink(QStringLiteral(
        R"((target_link_libraries\s*\(\s*([^\s()]+)\s+)(?!(?:PUBLIC|PRIVATE|INTERFACE|LINK_\w+)\b)(?=[^\s)]))"),
        QRegularExpression::CaseInsensitiveOption);
    bool changed = false;
    for (QStringList *list : {&s.keptBefore, &setup, &s.keptAfter}) {
        for (QString &text : *list) {
            qsizetype from = 0;
            for (auto m = plainLink.match(text, from); m.hasMatch();
                 m = plainLink.match(text, from)) {
                QString name;
                from = m.capturedEnd();
                if (expand(m.captured(2), &name) && targetNamed(name) >= 0) {
                    text.insert(from, "PUBLIC ");
                    changed = true;
                }
            }
        }
    }
    if (changed)
        s.notes << "PUBLIC was added to a target_link_libraries() line in the kept code, "
                   "because CMake needs all of them written the same way.";

    p.keptBefore = s.keptBefore.join("\n\n").trimmed();
    p.keptSetup = setup.join("\n\n").trimmed();
    p.keptAfter = s.keptAfter.join("\n\n").trimmed();
}

ImportResult Reader::read()
{
    ImportResult result;
    File file;
    if (!load(".", &file, &result.error))
        return result;

    Project &p = s.project;
    p.targets.clear();
    p.name = sanitizeName(QDir(m_root).dirName());
    p.version.clear();
    p.useC = true;
    p.useCxx = true;
    p.exportCompileCommands = false;
    p.minimumCMake = "3.16";
    for (const char *name : {"CMAKE_SOURCE_DIR", "CMAKE_CURRENT_SOURCE_DIR",
                             "CMAKE_CURRENT_LIST_DIR", "PROJECT_SOURCE_DIR"})
        s.vars.insert(name, {m_root});
    s.vars.insert("PROJECT_NAME", {p.name});

    m_packaged = file.text.contains(QLatin1String(kPackageBegin));
    Folder folder;
    run(file, 0, file.commands.size(), folder, System::Any, nullptr);
    finishFolder(folder);

    if (p.targets.isEmpty()) {
        result.error = "No program or library could be read from this CMakeLists.txt. It may "
                       "create them with functions, loops or folders the app cannot follow.";
        return result;
    }
    finish();

    // Untick a language no file uses when the file did not say which it wants.
    bool hasC = false, hasCxx = false;
    for (const FileSet &set : resolveAll(p, m_root))
        for (const QString &source : set.sources) {
            hasC |= fileKind(source) == FileKind::CSource;
            hasCxx |= fileKind(source) == FileKind::CxxSource;
        }
    bool explicitLanguages = false;
    for (const Command &c : std::as_const(file.commands))
        if (c.name == "project")
            for (const Arg &a : c.args)
                explicitLanguages |= a.text == "C" || a.text == "CXX";
    if (!explicitLanguages) {
        p.useC = hasC;
        p.useCxx = hasCxx || !hasC;
    }

    if (isUntouchedGeneratedText(file.text))
        p.addComments = file.text.contains("\n# The oldest CMake version");

    result.ok = true;
    result.project = p;
    result.kept = s.kept;
    result.notes = s.notes + m_folderNotes;
    result.notes.removeDuplicates();
    return result;
}

} // namespace

ImportResult importCMakeLists(const QString &root)
{
    return Reader(root).read();
}

} // namespace cmb
