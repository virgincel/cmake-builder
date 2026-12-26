#include "core/ProcessRunner.h"

#include <QRegularExpression>

#ifdef Q_OS_UNIX
#include <csignal>
#include <unistd.h>
#endif

namespace cmb {

ProcessRunner::ProcessRunner(QObject *parent) : QObject(parent)
{
    m_process.setProcessChannelMode(QProcess::MergedChannels);
#ifdef Q_OS_UNIX
    // Its own process group, so that stop() can reach compilers started by cmake.
    m_process.setChildProcessModifier([] { ::setpgid(0, 0); });
#endif
    connect(&m_process, &QProcess::readyRead, this, &ProcessRunner::readOutput);
    connect(&m_process, &QProcess::finished, this,
            [this](int code, QProcess::ExitStatus status) {
                readOutput();
                if (!m_stopping && status == QProcess::CrashExit)
                    emit output("\nThe program crashed.\n");
                else if (!m_stopping && code != 0)
                    emit output(QStringLiteral("\nEnded with exit code %1.\n").arg(code));
                stepEnded(status == QProcess::NormalExit && code == 0);
            });
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        // Other errors are followed by finished(); a failed start is not.
        if (error != QProcess::FailedToStart)
            return;
        emit output("Could not start \"" + m_current.program + "\". Is it installed?\n");
        stepEnded(false);
    });
}

ProcessRunner::~ProcessRunner()
{
    disconnect(&m_process, nullptr, this, nullptr);
    if (m_process.state() != QProcess::NotRunning) {
        killTree();
        m_process.waitForFinished(3000);
    }
}

void ProcessRunner::start(const QList<Step> &steps)
{
    if (m_running || steps.isEmpty())
        return;
    m_steps = steps;
    m_running = true;
    m_stopping = false;
    next();
}

void ProcessRunner::next()
{
    m_current = m_steps.takeFirst();
    if (m_current.before && !m_current.before(m_current)) {
        end(false);
        return;
    }
    emit output("\n=== " + m_current.title + " ===\n");
    m_decoder.resetState();
    m_process.setWorkingDirectory(m_current.workingDirectory);
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    for (const QString &entry : std::as_const(m_current.environment))
        environment.insert(entry.section('=', 0, 0), entry.section('=', 1));
    m_process.setProcessEnvironment(environment);
    m_process.start(m_current.program, m_current.arguments);
}

void ProcessRunner::stepEnded(bool success)
{
    success = success && !m_stopping;
    if (m_current.after)
        m_current.after(success);
    if (success && !m_steps.isEmpty())
        next();
    else
        end(success);
}

void ProcessRunner::end(bool success)
{
    m_steps.clear();
    m_running = false;
    emit finished(success);
}

void ProcessRunner::stop()
{
    if (!m_running || m_stopping)
        return;
    m_stopping = true;
    m_steps.clear();
    emit output("\nStopped.\n");
    killTree();
}

void ProcessRunner::killTree()
{
    const qint64 pid = m_process.processId();
    if (pid <= 0)
        return;
#ifdef Q_OS_UNIX
    ::kill(static_cast<pid_t>(-pid), SIGKILL);
#elif defined(Q_OS_WIN)
    QProcess::execute("taskkill", {"/T", "/F", "/PID", QString::number(pid)});
#endif
    m_process.kill();
}

void ProcessRunner::sendInput(const QString &line)
{
    if (m_process.state() != QProcess::NotRunning) // Starting buffers the text
        m_process.write(line.toLocal8Bit() + '\n');
}

void ProcessRunner::readOutput()
{
    QString text = m_decoder.decode(m_process.readAll());
    static const QRegularExpression colours(QStringLiteral("\x1B\\[[0-9;]*[A-Za-z]"));
    text.remove(colours);
    text.remove('\r');
    // Some graphics drivers print these under Wine; they look like errors but are not.
    static const QRegularExpression chatter(
        QStringLiteral("^(MESA[-A-Z]*: warning: )?pci id for fd \\d+: .*\n"),
        QRegularExpression::MultilineOption);
    text.remove(chatter);
    if (!text.isEmpty())
        emit output(text);
}

} // namespace cmb
