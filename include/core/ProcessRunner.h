#pragma once

#include <QList>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringDecoder>
#include <QStringList>

#include <functional>

namespace cmb {

struct Step {
    QString title; // shown above the output
    QString program;
    QStringList arguments;
    QString workingDirectory;
    // Runs just before the step and may fill it in. Returning false stops the whole job.
    std::function<bool(Step &)> before;
    std::function<void(bool)> after; // told whether the step succeeded
    QStringList environment = {};    // NAME=value, added to the usual environment
};

// Runs commands one after another without freezing the window.
class ProcessRunner : public QObject {
    Q_OBJECT
public:
    explicit ProcessRunner(QObject *parent = nullptr);
    ~ProcessRunner() override;

    void start(const QList<Step> &steps);
    void stop(); // also stops whatever the command itself started
    bool wasStopped() const { return m_stopping; } // of the last job
    bool isRunning() const { return m_running; }
    void sendInput(const QString &line);

signals:
    void output(const QString &text);
    void finished(bool success);

private:
    void next();
    void stepEnded(bool success);
    void end(bool success);
    void killTree();
    void readOutput();

    QProcess m_process;
    QStringDecoder m_decoder{QStringDecoder::System};
    QList<Step> m_steps;
    Step m_current;
    bool m_running = false;
    bool m_stopping = false;
};

} // namespace cmb
