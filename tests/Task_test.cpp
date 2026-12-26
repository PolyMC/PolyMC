#include <QSignalSpy>
#include <QTest>

#include <tasks/ConcurrentTask.h>
#include <tasks/MultipleOptionsTask.h>
#include <tasks/SequentialTask.h>
#include <tasks/Task.h>

#include <QList>

using namespace Qt::StringLiterals;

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

private Q_SLOTS:
    void test_SetStatus_NoMultiStep()
    {
        BasicTask t;
        QString status{u"test status"_s};

        t.setStatus(status);

        QCOMPARE(t.getStatus(), status);
        QCOMPARE(t.getStepStatus(), status);
    }

    void test_SetStatus_MultiStep()
    {
        BasicTask_MultiStep t;
        QString status{u"test status"_s};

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
        auto t1 = makeUniqueQObjectPtr<BasicTask>();
        auto t2 = makeUniqueQObjectPtr<BasicTask>();
        auto t3 = makeUniqueQObjectPtr<BasicTask>();
        const Task* p1 = t1.get();
        const Task* p2 = t2.get();
        const Task* p3 = t3.get();

        ConcurrentTask t;

        t.addTask(std::move(t1));
        t.addTask(std::move(t2));
        t.addTask(std::move(t3));

        QSignalSpy finished(&t, &Task::finished);
        t.start();
        QVERIFY2(!finished.isEmpty() || finished.wait(1000),
                 "Task didn't finish as it should.");
        verifyFinishedTasks(t, QList<const Task*>{p1, p2, p3},
                            QList<const Task*>{});
    }

    // Tests if starting new tasks after the 6 initial ones is working
    void test_moreConcurrentRun()
    {
        auto t1 = makeUniqueQObjectPtr<BasicTask>();
        auto t2 = makeUniqueQObjectPtr<BasicTask>();
        auto t3 = makeUniqueQObjectPtr<BasicTask>();
        auto t4 = makeUniqueQObjectPtr<BasicTask>();
        auto t5 = makeUniqueQObjectPtr<BasicTask>();
        auto t6 = makeUniqueQObjectPtr<BasicTask>();
        auto t7 = makeUniqueQObjectPtr<BasicTask>();
        auto t8 = makeUniqueQObjectPtr<BasicTask>();
        auto t9 = makeUniqueQObjectPtr<BasicTask>();
        const QList<const Task*> expected{t1.get(), t2.get(), t3.get(),
                                          t4.get(), t5.get(), t6.get(),
                                          t7.get(), t8.get(), t9.get()};

        ConcurrentTask t;

        t.addTask(std::move(t1));
        t.addTask(std::move(t2));
        t.addTask(std::move(t3));
        t.addTask(std::move(t4));
        t.addTask(std::move(t5));
        t.addTask(std::move(t6));
        t.addTask(std::move(t7));
        t.addTask(std::move(t8));
        t.addTask(std::move(t9));

        QSignalSpy finished(&t, &Task::finished);
        t.start();
        QVERIFY2(!finished.isEmpty() || finished.wait(1000),
                 "Task didn't finish as it should.");
        verifyFinishedTasks(t, expected, QList<const Task*>{});
    }

    void test_basicSequentialRun()
    {
        auto t1 = makeUniqueQObjectPtr<BasicTask>();
        auto t2 = makeUniqueQObjectPtr<BasicTask>();
        auto t3 = makeUniqueQObjectPtr<BasicTask>();
        const Task* p1 = t1.get();
        const Task* p2 = t2.get();
        const Task* p3 = t3.get();

        SequentialTask t;

        t.addTask(std::move(t1));
        t.addTask(std::move(t2));
        t.addTask(std::move(t3));

        QSignalSpy finished(&t, &Task::finished);
        t.start();
        QVERIFY2(!finished.isEmpty() || finished.wait(1000),
                 "Task didn't finish as it should.");
        verifyFinishedTasks(t, QList<const Task*>{p1, p2, p3},
                            QList<const Task*>{});
    }

    void test_basicMultipleOptionsRun()
    {
        auto t1 = makeUniqueQObjectPtr<BasicTask>();
        auto t2 = makeUniqueQObjectPtr<BasicTask>();
        auto t3 = makeUniqueQObjectPtr<BasicTask>();
        const Task* p1 = t1.get();
        const Task* p2 = t2.get();
        const Task* p3 = t3.get();

        MultipleOptionsTask t;

        t.addTask(std::move(t1));
        t.addTask(std::move(t2));
        t.addTask(std::move(t3));

        QSignalSpy finished(&t, &Task::finished);
        t.start();
        QVERIFY2(!finished.isEmpty() || finished.wait(1000),
                 "Task didn't finish as it should.");
        verifyFinishedTasks(t, QList<const Task*>{p1},
                            QList<const Task*>{p2, p3});
    }
};

QTEST_GUILESS_MAIN(TaskTest)

#include "Task_test.moc"
