#include <QSignalSpy>
#include <QTest>

#include <tasks/ConcurrentTask.h>
#include <tasks/MultipleOptionsTask.h>
#include <tasks/SequentialTask.h>
#include <tasks/Task.h>

#include <QList>

/* Does nothing. Only used for testing. */
class BasicTask : public Task
{
    Q_OBJECT

    friend class TaskTest;

private:
    void executeTask() override
    {
        emitSucceeded();
    };
};

/* Does nothing. Only used for testing. */
class BasicTask_MultiStep : public Task
{
    Q_OBJECT

    friend class TaskTest;

private:
    bool isMultiStep() const override
    {
        return true;
    }

    void executeTask() override {};
};

namespace
{
void verifyFinishedTasks(const Task& task, const QList<const Task*>& succeeded,
                         const QList<const Task*>& failed)
{
    QVERIFY2(task.wasSuccessful(),
             "Task finished but was not successful "
             "when it should have been.");
    for (auto subtask : succeeded)
    {
        QVERIFY(subtask->wasSuccessful());
    }
    for (auto subtask : failed)
    {
        QVERIFY(!subtask->wasSuccessful());
    }
}
}  // namespace

class TaskTest : public QObject
{
    Q_OBJECT

private slots:
    void test_SetStatus_NoMultiStep()
    {
        BasicTask t;
        QString status{"test status"};

        t.setStatus(status);

        QCOMPARE(t.getStatus(), status);
        QCOMPARE(t.getStepStatus(), status);
    }

    void test_SetStatus_MultiStep()
    {
        BasicTask_MultiStep t;
        QString status{"test status"};

        t.setStatus(status);

        QCOMPARE(t.getStatus(), status);
        // Even though it is multi step, it does not override the getStepStatus
        // method, so it should remain the same.
        QCOMPARE(t.getStepStatus(), status);
    }

    void test_SetProgress()
    {
        BasicTask t;
        int current = 42;
        int total = 207;

        t.setProgress(current, total);

        QCOMPARE(t.getProgress(), current);
        QCOMPARE(t.getTotalProgress(), total);
    }

    void test_basicRun()
    {
        BasicTask t;
        QSignalSpy finished(&t, &Task::finished);
        t.start();
        QVERIFY2(!finished.isEmpty() || finished.wait(1000),
                 "Task didn't finish as it should.");
        verifyFinishedTasks(t, QList<const Task*>{}, QList<const Task*>{});
    }

    void test_basicConcurrentRun()
    {
        Task::Ptr t1(new BasicTask);
        Task::Ptr t2(new BasicTask);
        Task::Ptr t3(new BasicTask);

        ConcurrentTask t;

        t.addTask(t1);
        t.addTask(t2);
        t.addTask(t3);

        QSignalSpy finished(&t, &Task::finished);
        t.start();
        QVERIFY2(!finished.isEmpty() || finished.wait(1000),
                 "Task didn't finish as it should.");
        verifyFinishedTasks(t, QList<const Task*>{t1.get(), t2.get(), t3.get()},
                            QList<const Task*>{});
    }

    // Tests if starting new tasks after the 6 initial ones is working
    void test_moreConcurrentRun()
    {
        Task::Ptr t1(new BasicTask);
        Task::Ptr t2(new BasicTask);
        Task::Ptr t3(new BasicTask);
        Task::Ptr t4(new BasicTask);
        Task::Ptr t5(new BasicTask);
        Task::Ptr t6(new BasicTask);
        Task::Ptr t7(new BasicTask);
        Task::Ptr t8(new BasicTask);
        Task::Ptr t9(new BasicTask);

        ConcurrentTask t;

        t.addTask(t1);
        t.addTask(t2);
        t.addTask(t3);
        t.addTask(t4);
        t.addTask(t5);
        t.addTask(t6);
        t.addTask(t7);
        t.addTask(t8);
        t.addTask(t9);

        QSignalSpy finished(&t, &Task::finished);
        t.start();
        QVERIFY2(!finished.isEmpty() || finished.wait(1000),
                 "Task didn't finish as it should.");
        verifyFinishedTasks(
            t,
            QList<const Task*>{t1.get(), t2.get(), t3.get(), t4.get(), t5.get(),
                               t6.get(), t7.get(), t8.get(), t9.get()},
            QList<const Task*>{});
    }

    void test_basicSequentialRun()
    {
        Task::Ptr t1(new BasicTask);
        Task::Ptr t2(new BasicTask);
        Task::Ptr t3(new BasicTask);

        SequentialTask t;

        t.addTask(t1);
        t.addTask(t2);
        t.addTask(t3);

        QSignalSpy finished(&t, &Task::finished);
        t.start();
        QVERIFY2(!finished.isEmpty() || finished.wait(1000),
                 "Task didn't finish as it should.");
        verifyFinishedTasks(t, QList<const Task*>{t1.get(), t2.get(), t3.get()},
                            QList<const Task*>{});
    }

    void test_basicMultipleOptionsRun()
    {
        Task::Ptr t1(new BasicTask);
        Task::Ptr t2(new BasicTask);
        Task::Ptr t3(new BasicTask);

        MultipleOptionsTask t;

        t.addTask(t1);
        t.addTask(t2);
        t.addTask(t3);

        QSignalSpy finished(&t, &Task::finished);
        t.start();
        QVERIFY2(!finished.isEmpty() || finished.wait(1000),
                 "Task didn't finish as it should.");
        verifyFinishedTasks(t, QList<const Task*>{t1.get()},
                            QList<const Task*>{t2.get(), t3.get()});
    }
};

QTEST_GUILESS_MAIN(TaskTest)

#include "Task_test.moc"
