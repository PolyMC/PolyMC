// SPDX-License-Identifier: GPL-3.0-only

#include <QDir>
#include <QFileInfo>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <memory>
#include <utility>

#include <FileSystem.h>
#include <InstanceList.h>
#include <InstanceTask.h>
#include <QObjectPtr.h>
#include <settings/INIFile.h>
#include <settings/INISettingsObject.h>

using namespace Qt::StringLiterals;

class StubInstanceTask : public InstanceTask
{
    Q_OBJECT
public:
    explicit StubInstanceTask(QString received = {}, bool override = false)
        : m_received(std::move(received)), m_override(override)
    {
    }

protected:
    void executeTask() override
    {
        if (m_modified_name.isEmpty() && !m_received.isEmpty())
        {
            m_modified_name = m_received;
        }
        if (m_override)
        {
            setOverride(true);
            (void)FS::write(FS::pathCombine(m_stagingPath, u"updated.txt"_s),
                            "ok");
        }
        else
        {
            INIFile ini;
            ini.set(u"InstanceType"_s, u"OneSix"_s);
            ini.set(u"name"_s, name());
            QVERIFY(ini.saveFile(
                FS::pathCombine(m_stagingPath, u"instance.cfg"_s)));
        }
        emitSucceeded();
    }

private:
    QString m_received;
    bool m_override = false;
};

namespace
{
struct StagingEnv
{
    QTemporaryDir dir;
    QString inst_dir = dir.filePath(u"instances"_s);
    InstanceList list{
        std::make_shared<INISettingsObject>(dir.filePath(u"global.cfg"_s)),
        inst_dir};

    bool run(InstanceTask* task)
    {
        const unique_qobject_ptr<Task> wrapped(list.wrapInstanceTask(task));
        QSignalSpy finished(wrapped.get(), &Task::finished);
        wrapped->start();
        if (!wrapped->isFinished())
        {
            (void)finished.wait(10000);
        }
        return wrapped->isFinished() && wrapped->wasSuccessful();
    }

    bool runShared(const QString& received, const QString& typed = {})
    {
        auto* task = new StubInstanceTask(received);
        InstanceName instance_name(u"Shared instance"_s, {});
        if (!typed.isEmpty())
        {
            instance_name.setName(typed);
        }
        task->setName(instance_name);
        return run(task);
    }
};
}  // namespace

class InstanceStagingTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void test_updatedTypedAndExistingNames()
    {
        StagingEnv env;

        QVERIFY(env.runShared(u"Cobblestone Adventures"_s));
        const auto first = env.list.getInstanceById(u"Cobblestone Adventures"_s);
        QVERIFY(first != nullptr);
        QCOMPARE(first->name(), u"Cobblestone Adventures"_s);
        QVERIFY(!QDir(FS::pathCombine(env.inst_dir, u"Shared instance"_s))
                     .exists());

        QVERIFY(env.runShared(u"Cobblestone Adventures"_s, u"My Custom Pack"_s));
        const auto custom = env.list.getInstanceById(u"My Custom Pack"_s);
        QVERIFY(custom != nullptr);
        QCOMPARE(custom->name(), u"My Custom Pack"_s);

        const QString cfg = FS::pathCombine(
            env.inst_dir, u"Cobblestone Adventures"_s, u"instance.cfg"_s);
        const QByteArray before = FS::read(cfg).valueOr({});
        QVERIFY(env.runShared(u"Cobblestone Adventures"_s));
        const auto second =
            env.list.getInstanceById(u"Cobblestone Adventures(1)"_s);
        QVERIFY(second != nullptr);
        QCOMPARE(second->name(), u"Cobblestone Adventures"_s);
        QCOMPARE(FS::read(cfg).valueOr({}), before);
    }

    void test_hostileAndLongNames()
    {
        StagingEnv env;
        const QString boundary_emoji =
            QString(197, u'a') + u"\U0001F600"_s.repeated(20);
        const QStringList names{
            u"../../evil"_s, u".."_s, u"a/b"_s, QString(100, u'\u3042'),
            boundary_emoji,  boundary_emoji,
        };
        const QDir root(QDir(env.inst_dir).canonicalPath());
        for (const auto& candidate : names)
        {
            const int before = env.list.count();
            QVERIFY2(env.runShared(candidate), qPrintable(candidate));
            QCOMPARE(env.list.count(), before + 1);
            const auto inst = env.list.at(env.list.count() - 1);
            QVERIFY(FS::isSafeFileName(inst->id()));
            QVERIFY(inst->id().toUtf8().size() <= 255);
            QVERIFY(!inst->id().back().isHighSurrogate());
            QCOMPARE(QFileInfo(inst->instanceRoot()).dir(), root);
        }
    }

    void test_overrideAndExplicitTarget()
    {
        StagingEnv env;
        QVERIFY(FS::write(
            FS::pathCombine(env.inst_dir, u"custom-folder"_s, u"instance.cfg"_s),
            "InstanceType=OneSix\nname=Custom\n"
            "ManagedPack=true\nManagedPackName=CoolPack\n"));
        QVERIFY(FS::write(
            FS::pathCombine(env.inst_dir, u"target-folder"_s, u"instance.cfg"_s),
            "InstanceType=OneSix\nname=Target\n"));
        env.list.loadList();

        auto* override_task = new StubInstanceTask({}, true);
        override_task->setName(InstanceName(u"CoolPack"_s, u"2.0"_s));
        QVERIFY(env.run(override_task));
        QCOMPARE(env.list.count(), 2);
        QVERIFY(QFileInfo::exists(FS::pathCombine(
            env.inst_dir, u"custom-folder"_s, u"updated.txt"_s)));

        auto* target_task = new StubInstanceTask({}, true);
        target_task->setName(u"Target"_s);
        target_task->setTargetInstanceId(u"target-folder"_s);
        QVERIFY(env.run(target_task));
        QCOMPARE(env.list.count(), 2);
        QVERIFY(QFileInfo::exists(FS::pathCombine(
            env.inst_dir, u"target-folder"_s, u"updated.txt"_s)));
    }
};

QTEST_GUILESS_MAIN(InstanceStagingTest)

#include "InstanceStaging_test.moc"
