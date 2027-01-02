// SPDX-License-Identifier: GPL-3.0-only
#include <QAction>
#include <QLabel>
#include <QTemporaryDir>
#include <QTest>

#include "FileSystem.h"
#include "NBT.h"
#include "minecraft/MinecraftInstance.h"
#include "settings/SettingsObject.h"
#include "ui/pages/instance/ServersPage.h"

using namespace Qt::StringLiterals;

namespace
{
InstancePtr makeTestInstance(const QString& root)
{
    auto global_settings = std::make_shared<SettingsObject>(
        FS::pathCombine(root, u"global.cfg"_s));
    const QString inst_root = FS::pathCombine(root, u"inst"_s);
    auto inst_settings = std::make_shared<SettingsObject>(
        FS::pathCombine(inst_root, u"instance.cfg"_s));
    return std::make_shared<MinecraftInstance>(global_settings, inst_settings,
                                               inst_root);
}
}  // namespace

class ServersPageTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void nbtRejectsTrailingBytes()
    {
        NBT::Compound root;
        root.set("servers", NBT::Tag::makeList(NBT::List()));
        const auto serialized = NBT::serialize(root);
        QVERIFY(serialized);
        QVERIFY(NBT::parse(serialized.value()));

        QByteArray with_trailing = serialized.value();
        with_trailing.append('\x7f');
        QVERIFY(!NBT::parse(with_trailing));
    }

    void corruptServersDatIsReadOnlyAndNotOverwritten()
    {
        QTemporaryDir temp_dir;
        QVERIFY(temp_dir.isValid());

        auto inst = makeTestInstance(temp_dir.path());
        const QString dat_path =
            FS::pathCombine(inst->gameRoot(), u"servers.dat"_s);
        const QByteArray damaged("not-valid-nbt-data");
        QVERIFY(FS::write(dat_path, damaged));

        {
            ServersPage page(inst);
            page.openedImpl();

            auto* add_action = page.findChild<QAction*>(u"actionAdd"_s);
            QVERIFY(add_action != nullptr);
            QVERIFY(!add_action->isEnabled());

            add_action->trigger();
            page.closedImpl();
        }

        const auto after = FS::read(dat_path);
        QVERIFY(after);
        QCOMPARE(after.value(), damaged);
    }

    void validServersDatLoadsAndSaves()
    {
        QTemporaryDir temp_dir;
        QVERIFY(temp_dir.isValid());

        auto inst = makeTestInstance(temp_dir.path());
        const QString dat_path =
            FS::pathCombine(inst->gameRoot(), u"servers.dat"_s);

        {
            ServersPage page(inst);
            page.openedImpl();

            auto* add_action = page.findChild<QAction*>(u"actionAdd"_s);
            QVERIFY(add_action != nullptr);
            QVERIFY(add_action->isEnabled());

            add_action->trigger();
            page.closedImpl();
        }

        const auto saved = FS::read(dat_path);
        QVERIFY(saved);
        const auto parsed = NBT::parse(saved.value());
        QVERIFY(parsed);
        const NBT::Tag* servers = parsed.value().m_compound.find("servers");
        QVERIFY(servers != nullptr && servers->asList() != nullptr);
        QCOMPARE(servers->asList()->m_elements.size(), size_t{1});
    }
};

QTEST_MAIN(ServersPageTest)

#include "ServersPage_test.moc"
