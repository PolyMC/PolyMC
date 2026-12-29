#pragma once
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QString>
#include <QTimer>

#include "QObjectPtr.h"

#include "JavaVersion.h"

class JavaChecker;

struct JavaCheckResult
{
    QString path;
    QString mojangPlatform;
    QString realPlatform;
    JavaVersion javaVersion;
    QString javaVendor;
    QString outLog;
    QString errorLog;
    bool is_64bit = false;
    int id = 0;
    enum class Validity
    {
        Errored,
        ReturnedInvalidData,
        Valid
    } validity = Validity::Errored;
};

Q_DECLARE_TYPEINFO(JavaCheckResult, Q_RELOCATABLE_TYPE);

using JavaCheckerPtr = unique_qobject_ptr<JavaChecker>;
class JavaChecker : public QObject
{
    Q_OBJECT
public:
    explicit JavaChecker(QObject* parent = nullptr);
    void performCheck();

    QString m_path;
    QString m_args;
    int m_id = 0;
    int m_minMem = 0;
    int m_maxMem = 0;
    int m_permGen = 64;

Q_SIGNALS:
    void checkFinished(const JavaCheckResult& result);

private Q_SLOTS:
    void reportMissingChecker();

private:
    QPointer<QProcess> process;
    QTimer killTimer;
    QString m_stdout;
    QString m_stderr;
public Q_SLOTS:
    void timeout();
    void finished(int exitcode, QProcess::ExitStatus status);
    void error(QProcess::ProcessError err);
    void stdoutReady();
    void stderrReady();
};
