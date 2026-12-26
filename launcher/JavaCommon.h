#pragma once
#include "QObjectPtr.h"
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
bool checkJVMArgs(QString args, QWidget* parent);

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
    TestCheck(QWidget* parent, QString path, QString args, int minMem,
              int maxMem, int permGen)
        : m_parent(parent),
          m_path(path),
          m_args(args),
          m_minMem(minMem),
          m_maxMem(maxMem),
          m_permGen(permGen)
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
