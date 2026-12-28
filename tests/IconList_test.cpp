// SPDX-License-Identifier: GPL-3.0-only

#include <QDir>
#include <QTemporaryDir>
#include <QTest>

#include <FileSystem.h>
#include <icons/IconList.h>

using namespace Qt::StringLiterals;

class IconListTest : public QObject
{
    Q_OBJECT

    static QByteArray svg(const QByteArray& color)
    {
        return "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"8\" "
               "height=\"8\"><rect width=\"8\" height=\"8\" fill=\"" +
               color + "\"/></svg>";
    }

private Q_SLOTS:
    void test_importIcon()
    {
        const QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto builtins = dir.filePath(u"builtins"_s);
        const auto icons = dir.filePath(u"icons"_s);
        const auto pack = dir.filePath(u"pack/castle.svg"_s);
        const auto pack_grass = dir.filePath(u"pack/grass.svg"_s);
        const auto own_icon = FS::pathCombine(icons, u"castle.svg"_s);
        QVERIFY(
            FS::write(FS::pathCombine(builtins, u"grass.svg"_s), svg("green")));
        QVERIFY(FS::write(own_icon, svg("red")));
        QVERIFY(FS::write(pack, svg("blue")));
        QVERIFY(FS::write(pack_grass, svg("blue")));

        IconList list({builtins}, icons);

        // A different icon has the name already, so it must be kept
        QCOMPARE(list.importIcon(pack), u"castle_2"_s);
        QCOMPARE(FS::read(own_icon).value(), svg("red"));
        QCOMPARE(FS::read(FS::pathCombine(icons, u"castle_2.svg"_s)).value(),
                 svg("blue"));

        // The same icon isn't installed twice
        QCOMPARE(list.importIcon(pack), u"castle_2"_s);
        QCOMPARE(QDir(icons).entryList(QDir::Files).size(), 2);

        // An icon file would replace the built-in icon with that name
        QCOMPARE(list.importIcon(pack_grass), u"grass_2"_s);

        QVERIFY(FS::write(pack, svg("red")));
        QCOMPARE(list.importIcon(pack), u"castle"_s);
    }

    void test_importUnusedName()
    {
        const QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto icons = dir.filePath(u"icons"_s);
        const auto pack = dir.filePath(u"pack/my.castle.svg"_s);
        QVERIFY(FS::write(pack, svg("blue")));

        IconList list({}, icons);
        QCOMPARE(list.importIcon(pack), u"my.castle"_s);
        QVERIFY(QFile::exists(FS::pathCombine(icons, u"my.castle.svg"_s)));
    }
};

QTEST_GUILESS_MAIN(IconListTest)

#include "IconList_test.moc"
