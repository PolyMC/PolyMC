#pragma once
#include "QObjectPtr.h"
#include "Result.h"
#include <java/JavaChecker.h>

#include <QObject>
#include <QPointer>
#include <QString>
#include <QWidget>

/**
 * Common UI bits for the java pages to use.
 */
namespace JavaCommon
{
[[nodiscard]] Result<> validateJVMArgs(const QString& args);
bool checkJVMArgs(const QString& args, QWidget* parent);

// Show a dialog saying that the Java binary was usable
void javaWasOk(QWidget* parent, const JavaCheckResult& result);
// Show a dialog saying that the Java binary was not usable because of bad
// options
void javaArgsWereBad(QWidget* parent, const JavaCheckResult& result);
// Show a dialog saying that the Java binary was not usable
void javaBinaryWasBad(QWidget* parent, const JavaCheckResult& result);
// Show a dialog if we couldn't find Java Checker
void javaCheckNotFound(QWidget* parent);

class TestCheck : public QObject
{
    Q_OBJECT
public:
    TestCheck(QWidget* parent, const QString& path, const QString& args,
              int minmem, int maxmem, int permgen)
        : m_parent(parent),
          m_path(path),
          m_args(args),
          m_minMem(minmem),
          m_maxMem(maxmem),
          m_permGen(permgen)
    {
    }
    virtual ~TestCheck() {};

    void run();

Q_SIGNALS:
    void finished();

private Q_SLOTS:
    void checkFinished(const JavaCheckResult& result);
    void checkFinishedWithArgs(const JavaCheckResult& result);

private:
    unique_qobject_ptr<JavaChecker> checker;
    QPointer<QWidget> m_parent;
    QString m_path;
    QString m_args;
    int m_minMem = 0;
    int m_maxMem = 0;
    int m_permGen = 64;
};
}  // namespace JavaCommon
