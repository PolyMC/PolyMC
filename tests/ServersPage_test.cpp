// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include <QAbstractButton>
#include <QAbstractItemModel>
#include <QAccessible>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QFrame>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QTreeView>

#ifndef Q_OS_WIN32
#include <unistd.h>
#endif

#include "FileSystem.h"
#include "NBT.h"
#include "minecraft/MinecraftInstance.h"
#include "settings/SettingsObject.h"
#include "ui/pages/instance/ServersPage.h"

using namespace Qt::StringLiterals;

namespace
{
struct ServerSpec
{
    QString name;
    QString ip;
    int accept_textures = 0;  // 0=ask (omitted), 1=always, 2=never
};

InstancePtr makeTestInstance(const QString& base_dir)
{
    auto global_settings = std::make_shared<SettingsObject>(
        FS::pathCombine(base_dir, u"global.cfg"_s));
    const QString inst_root = FS::pathCombine(base_dir, u"instance"_s);
    const bool ok = FS::ensureFolderPathExists(inst_root);
    Q_UNUSED(ok);
    auto inst_settings = std::make_shared<SettingsObject>(
        FS::pathCombine(inst_root, u"instance.cfg"_s));
    return std::make_shared<MinecraftInstance>(global_settings, inst_settings,
                                               inst_root);
}

QByteArray makeServersDatBytes(const QList<ServerSpec>& specs,
                               NBT::TagType empty_elem_type = NBT::TagType::End)
{
    NBT::Compound root;
    NBT::List list;
    list.m_element_type = empty_elem_type;
    for (const auto& spec : specs)
    {
        NBT::Compound entry;
        entry.set("name", NBT::Tag::makeString(spec.name));
        entry.set("ip", NBT::Tag::makeString(spec.ip));
        if (spec.accept_textures == 1)
        {
            entry.set("acceptTextures", NBT::Tag::makeByte(1));
        }
        else if (spec.accept_textures == 2)
        {
            entry.set("acceptTextures", NBT::Tag::makeByte(0));
        }
        list.append(NBT::Tag::makeCompound(std::move(entry)));
    }
    root.set("servers", NBT::Tag::makeList(std::move(list)));
    const auto serialized = NBT::serialize(root);
    Q_ASSERT(serialized);
    return serialized.value();
}

struct PageControls
{
    QFrame* error_banner = nullptr;
    QLabel* error_label = nullptr;
    QPushButton* reload_button = nullptr;
    QPushButton* backup_reset_button = nullptr;
    QPushButton* retry_save_button = nullptr;
    QTreeView* view = nullptr;
    QLineEdit* name_line = nullptr;
    QLineEdit* address_line = nullptr;
    QComboBox* resource_combo = nullptr;
    QAction* action_add = nullptr;
    QAction* action_remove = nullptr;
    QAction* action_move_up = nullptr;
    QAction* action_move_down = nullptr;
    QAction* action_join = nullptr;
    QAction* action_refresh = nullptr;
};

PageControls findControls(ServersPage& page)
{
    PageControls c;
    c.error_banner = page.findChild<QFrame*>(u"errorBanner"_s);
    c.error_label = page.findChild<QLabel*>(u"errorLabel"_s);
    c.reload_button = page.findChild<QPushButton*>(u"reloadButton"_s);
    c.backup_reset_button =
        page.findChild<QPushButton*>(u"backupResetButton"_s);
    c.retry_save_button = page.findChild<QPushButton*>(u"retrySaveButton"_s);
    c.view = page.findChild<QTreeView*>(u"serversView"_s);
    c.name_line = page.findChild<QLineEdit*>(u"nameLine"_s);
    c.address_line = page.findChild<QLineEdit*>(u"addressLine"_s);
    c.resource_combo = page.findChild<QComboBox*>(u"resourceComboBox"_s);
    c.action_add = page.findChild<QAction*>(u"actionAdd"_s);
    c.action_remove = page.findChild<QAction*>(u"actionRemove"_s);
    c.action_move_up = page.findChild<QAction*>(u"actionMove_Up"_s);
    c.action_move_down = page.findChild<QAction*>(u"actionMove_Down"_s);
    c.action_join = page.findChild<QAction*>(u"actionJoin"_s);
    c.action_refresh = page.findChild<QAction*>(u"actionRefresh"_s);
    return c;
}

class MessageBoxResponder : public QObject
{
    Q_OBJECT
public:
    explicit MessageBoxResponder(QMessageBox::StandardButton button,
                                 QObject* parent = nullptr)
        : QObject(parent), m_buttons{button}
    {
    }

    explicit MessageBoxResponder(QList<QMessageBox::StandardButton> buttons,
                                 QObject* parent = nullptr)
        : QObject(parent), m_buttons(std::move(buttons))
    {
    }

    int handledCount() const
    {
        return m_handled;
    }

    QMessageBox::Icon iconAt(int index) const
    {
        return m_icons.at(index);
    }

public Q_SLOTS:
    void respond()
    {
        if (m_handled >= m_buttons.size())
        {
            return;
        }
        QWidget* active = QApplication::activeModalWidget();
        auto* box = qobject_cast<QMessageBox*>(active);
        if (!box)
        {
            const auto widgets = QApplication::topLevelWidgets();
            for (QWidget* w : widgets)
            {
                if (auto* candidate = qobject_cast<QMessageBox*>(w);
                    candidate && candidate->isVisible())
                {
                    box = candidate;
                    break;
                }
            }
        }
        if (box)
        {
            if (auto* btn = box->button(m_buttons[m_handled]))
            {
                m_icons.append(box->icon());
                ++m_handled;
                m_retries = 0;
                if (m_handled < m_buttons.size())
                {
                    QTimer::singleShot(0, this, &MessageBoxResponder::respond);
                }
                btn->click();
                return;
            }
        }
        if (++m_retries < 20)
        {
            QTimer::singleShot(10, this, &MessageBoxResponder::respond);
        }
    }

private:
    QList<QMessageBox::StandardButton> m_buttons;
    QList<QMessageBox::Icon> m_icons;
    int m_handled = 0;
    int m_retries = 0;
};

#ifndef Q_OS_WIN32
struct RestorePermissionsGuard
{
    QString path;
    QFileDevice::Permissions perms;

    ~RestorePermissionsGuard()
    {
        QFile::setPermissions(path, perms);
    }
};
#endif
}  // namespace

class ServersPageTest : public QObject
{
    Q_OBJECT

private:
    void verifyDamagedState(ServersPage& page, const char* context)
    {
        const PageControls c = findControls(page);
        QVERIFY2(c.error_banner != nullptr, context);
        QVERIFY2(c.error_label != nullptr, context);
        QVERIFY2(c.reload_button != nullptr, context);
        QVERIFY2(c.backup_reset_button != nullptr, context);
        QVERIFY2(c.retry_save_button != nullptr, context);
        QVERIFY2(c.view != nullptr && c.view->model() != nullptr, context);
        QVERIFY2(c.action_add != nullptr, context);

        QVERIFY2(!c.error_banner->isHidden(), context);
        QVERIFY2(!c.error_label->text().isEmpty(), context);
        QVERIFY2(!c.reload_button->isHidden(), context);
        QVERIFY2(c.reload_button->isEnabled(), context);
        QVERIFY2(!c.backup_reset_button->isHidden(), context);
        QVERIFY2(c.backup_reset_button->isEnabled(), context);
        QVERIFY2(c.retry_save_button->isHidden(), context);

        QCOMPARE(c.view->model()->rowCount(), 0);
        QVERIFY2(!c.action_add->isEnabled(), context);
        QVERIFY2(!c.action_remove->isEnabled(), context);
        QVERIFY2(!c.action_move_up->isEnabled(), context);
        QVERIFY2(!c.action_move_down->isEnabled(), context);
        QVERIFY2(!c.action_join->isEnabled(), context);
        QVERIFY2(!c.action_refresh->isEnabled(), context);
        QVERIFY2(!c.name_line->isEnabled(), context);
        QVERIFY2(!c.address_line->isEnabled(), context);
        QVERIFY2(!c.resource_combo->isEnabled(), context);

        // Triggering actions in error state must remain a no-op.
        c.action_add->trigger();
        c.action_remove->trigger();
        c.action_move_up->trigger();
        c.action_move_down->trigger();
        QCOMPARE(c.view->model()->rowCount(), 0);
    }

private Q_SLOTS:
    void testNbtParseRejectsTrailingBytes()
    {
        const QByteArray valid = makeServersDatBytes({});
        const auto ok = NBT::parse(valid);
        QVERIFY(bool(ok));

        QByteArray with_zero = valid;
        with_zero.append('\0');
        const auto err_zero = NBT::parse(with_zero);
        QVERIFY(!bool(err_zero));

        QByteArray with_junk = valid;
        with_junk.append("trailing-garbage");
        const auto err_junk = NBT::parse(with_junk);
        QVERIFY(!bool(err_junk));
    }

    void testMissingServersDatCreatesCleanly()
    {
        QTemporaryDir temp_dir;
        QVERIFY(temp_dir.isValid());
        InstancePtr inst = makeTestInstance(temp_dir.path());
        const QString servers_path =
            FS::pathCombine(inst->gameRoot(), u"servers.dat"_s);
        QVERIFY(!QFileInfo::exists(servers_path));

        {
            ServersPage page(inst);
            page.show();
            page.openedImpl();

            const PageControls c = findControls(page);
            QVERIFY(c.error_banner->isHidden());
            QVERIFY(c.error_label->text().isEmpty());
            QCOMPARE(c.view->model()->rowCount(), 0);
            QVERIFY(c.action_add->isEnabled());
            QVERIFY(!c.action_refresh->isEnabled());

            c.action_add->trigger();
            QCOMPARE(c.view->model()->rowCount(), 1);
            QVERIFY(c.name_line->isEnabled());
            QVERIFY(c.address_line->isEnabled());
            QVERIFY(c.resource_combo->isEnabled());

            c.name_line->setText(u"Local Test"_s);
            Q_EMIT c.name_line->textEdited(u"Local Test"_s);
            c.address_line->setText(u"127.0.0.1:1"_s);
            Q_EMIT c.address_line->textEdited(u"127.0.0.1:1"_s);
            c.resource_combo->setCurrentIndex(1);

            page.closedImpl();
            QVERIFY(c.error_banner->isHidden());
        }

        QVERIFY(QFileInfo::exists(servers_path));
        {
            ServersPage reopened(inst);
            reopened.show();
            reopened.openedImpl();
            const PageControls c = findControls(reopened);
            QVERIFY(c.error_banner->isHidden());
            QCOMPARE(c.view->model()->rowCount(), 1);
            QCOMPARE(c.view->model()->index(0, 0).data().toString(),
                     u"Local Test"_s);
            QCOMPARE(c.view->model()->index(0, 1).data().toString(),
                     u"127.0.0.1:1"_s);
            QVERIFY(c.action_refresh->isEnabled());

            c.view->selectionModel()->setCurrentIndex(
                c.view->model()->index(0, 0),
                QItemSelectionModel::SelectCurrent |
                    QItemSelectionModel::Clear | QItemSelectionModel::Rows);
            QCOMPARE(c.resource_combo->currentIndex(), 1);
            reopened.closedImpl();
        }
    }

    void testValidEmptyServersDatEndAndCompound()
    {
        const NBT::TagType empty_types[] = {NBT::TagType::End,
                                            NBT::TagType::Compound};
        for (const NBT::TagType elem_type : empty_types)
        {
            QTemporaryDir temp_dir;
            QVERIFY(temp_dir.isValid());
            InstancePtr inst = makeTestInstance(temp_dir.path());
            QVERIFY(FS::ensureFolderPathExists(inst->gameRoot()));
            const QString servers_path =
                FS::pathCombine(inst->gameRoot(), u"servers.dat"_s);
            const QByteArray raw = makeServersDatBytes({}, elem_type);
            QVERIFY(bool(FS::write(servers_path, raw)));

            ServersPage page(inst);
            page.openedImpl();
            const PageControls c = findControls(page);
            QVERIFY(c.error_banner->isHidden());
            QCOMPARE(c.view->model()->rowCount(), 0);
            QVERIFY(c.action_add->isEnabled());
            page.closedImpl();
        }
    }

    void testValidServersEditReorderAndSave()
    {
        QTemporaryDir temp_dir;
        QVERIFY(temp_dir.isValid());
        InstancePtr inst = makeTestInstance(temp_dir.path());
        QVERIFY(FS::ensureFolderPathExists(inst->gameRoot()));
        const QString servers_path =
            FS::pathCombine(inst->gameRoot(), u"servers.dat"_s);
        const QByteArray initial =
            makeServersDatBytes({{u"Alpha"_s, u"127.0.0.1:1"_s, 0},
                                 {u"Beta"_s, u"127.0.0.1:2"_s, 2}});
        QVERIFY(bool(FS::write(servers_path, initial)));

        {
            ServersPage page(inst);
            page.show();
            page.openedImpl();
            const PageControls c = findControls(page);
            QVERIFY(c.error_banner->isHidden());
            QCOMPARE(c.view->model()->rowCount(), 2);

            c.view->selectionModel()->setCurrentIndex(
                c.view->model()->index(0, 0),
                QItemSelectionModel::SelectCurrent |
                    QItemSelectionModel::Clear | QItemSelectionModel::Rows);
            c.action_move_down->trigger();
            QCOMPARE(c.view->model()->index(0, 0).data().toString(), u"Beta"_s);
            QCOMPARE(c.view->model()->index(1, 0).data().toString(),
                     u"Alpha"_s);

            c.name_line->setText(u"Alpha Edited"_s);
            Q_EMIT c.name_line->textEdited(u"Alpha Edited"_s);
            page.closedImpl();
        }

        const auto reloaded_raw = FS::read(servers_path);
        QVERIFY(bool(reloaded_raw));
        const auto parsed = NBT::parse(reloaded_raw.value());
        QVERIFY(bool(parsed));
        const NBT::Tag* list_tag = parsed.value().m_compound.find("servers");
        QVERIFY(list_tag != nullptr && list_tag->asList() != nullptr);
        QCOMPARE(list_tag->asList()->m_elements.size(), size_t{2});
        QCOMPARE(list_tag->asList()
                     ->m_elements[0]
                     .asCompound()
                     ->find("name", NBT::TagType::String)
                     ->asString(),
                 u"Beta"_s);
        QCOMPARE(list_tag->asList()
                     ->m_elements[1]
                     .asCompound()
                     ->find("name", NBT::TagType::String)
                     ->asString(),
                 u"Alpha Edited"_s);
    }

    void testDamagedServersDatVariantsNeverOverwritten()
    {
        struct Case
        {
            const char* name;
            QByteArray bytes;
        };

        const QByteArray valid_one =
            makeServersDatBytes({{u"KeepMe"_s, u"127.0.0.1:1"_s, 1}});
        QByteArray truncated = valid_one.left(valid_one.size() / 2);
        QByteArray trailing = valid_one;
        trailing.append("JUNK");

        QByteArray non_empty_root_name;
        {
            NBT::Compound root;
            root.set("servers", NBT::Tag::makeList(NBT::List{}));
            const auto res = NBT::serialize(root, "wrongroot");
            QVERIFY(bool(res));
            non_empty_root_name = res.value();
        }

        QByteArray empty_root_compound;
        {
            NBT::Compound root;
            const auto res = NBT::serialize(root);
            QVERIFY(bool(res));
            empty_root_compound = res.value();
        }

        QByteArray missing_servers_tag;
        {
            NBT::Compound root;
            root.set("other", NBT::Tag::makeString(u"value"_s));
            const auto res = NBT::serialize(root);
            QVERIFY(bool(res));
            missing_servers_tag = res.value();
        }

        QByteArray wrong_type_string;
        {
            NBT::Compound root;
            root.set("servers", NBT::Tag::makeString(u"not-a-list"_s));
            const auto res = NBT::serialize(root);
            QVERIFY(bool(res));
            wrong_type_string = res.value();
        }

        QByteArray wrong_type_int;
        {
            NBT::Compound root;
            root.set("servers", NBT::Tag::makeInt(42));
            const auto res = NBT::serialize(root);
            QVERIFY(bool(res));
            wrong_type_int = res.value();
        }

        QByteArray wrong_list_elem_nonempty;
        {
            NBT::Compound root;
            NBT::List list;
            list.append(NBT::Tag::makeString(u"bad-entry"_s));
            root.set("servers", NBT::Tag::makeList(std::move(list)));
            const auto res = NBT::serialize(root);
            QVERIFY(bool(res));
            wrong_list_elem_nonempty = res.value();
        }

        QByteArray wrong_list_elem_empty;
        {
            NBT::Compound root;
            NBT::List list;
            list.m_element_type = NBT::TagType::Int;
            root.set("servers", NBT::Tag::makeList(std::move(list)));
            const auto res = NBT::serialize(root);
            QVERIFY(bool(res));
            wrong_list_elem_empty = res.value();
        }

        const QList<Case> cases = {
            {"corrupt-bytes", QByteArray("NOT_VALID_NBT_DATA_12345")},
            {"empty-zero-byte", QByteArray()},
            {"truncated-nbt", truncated},
            {"trailing-garbage", trailing},
            {"non-empty-root-name", non_empty_root_name},
            {"empty-root-compound", empty_root_compound},
            {"missing-servers-tag", missing_servers_tag},
            {"wrong-type-string", wrong_type_string},
            {"wrong-type-int", wrong_type_int},
            {"wrong-list-elem-nonempty", wrong_list_elem_nonempty},
            {"wrong-list-elem-empty", wrong_list_elem_empty},
        };

        for (const auto& tc : cases)
        {
            QTemporaryDir temp_dir;
            QVERIFY(temp_dir.isValid());
            InstancePtr inst = makeTestInstance(temp_dir.path());
            QVERIFY(FS::ensureFolderPathExists(inst->gameRoot()));
            const QString servers_path =
                FS::pathCombine(inst->gameRoot(), u"servers.dat"_s);
            QVERIFY2(bool(FS::write(servers_path, tc.bytes)), tc.name);

            {
                ServersPage page(inst);
                page.openedImpl();
                verifyDamagedState(page, tc.name);
                page.closedImpl();
            }

            const auto after = FS::read(servers_path);
            QVERIFY2(bool(after), tc.name);
            QVERIFY2(after.value() == tc.bytes, tc.name);
        }
    }

    void testDirectoryUnreadableAndSymlinks()
    {
        // Directory at servers.dat
        {
            QTemporaryDir temp_dir;
            QVERIFY(temp_dir.isValid());
            InstancePtr inst = makeTestInstance(temp_dir.path());
            const QString servers_path =
                FS::pathCombine(inst->gameRoot(), u"servers.dat"_s);
            QVERIFY(FS::ensureFolderPathExists(servers_path));

            {
                ServersPage page(inst);
                page.openedImpl();
                verifyDamagedState(page, "directory");
                page.closedImpl();
            }
            QVERIFY(QFileInfo(servers_path).isDir());
        }

#ifndef Q_OS_WIN32
        // Unreadable file (skip when running as root, which bypasses 0000 mode)
        if (::geteuid() != 0)
        {
            QTemporaryDir temp_dir;
            QVERIFY(temp_dir.isValid());
            InstancePtr inst = makeTestInstance(temp_dir.path());
            QVERIFY(FS::ensureFolderPathExists(inst->gameRoot()));
            const QString servers_path =
                FS::pathCombine(inst->gameRoot(), u"servers.dat"_s);
            const QByteArray payload =
                makeServersDatBytes({{u"Secret"_s, u"127.0.0.1:1"_s, 0}});
            QVERIFY(bool(FS::write(servers_path, payload)));
            QVERIFY(QFile::setPermissions(servers_path,
                                          QFileDevice::Permissions{}));

            {
                ServersPage page(inst);
                page.openedImpl();
                verifyDamagedState(page, "unreadable-file");
                page.closedImpl();
            }

            QVERIFY(QFile::setPermissions(
                servers_path,
                QFileDevice::ReadOwner | QFileDevice::WriteOwner));
            const auto after = FS::read(servers_path);
            QVERIFY(bool(after));
            QCOMPARE(after.value(), payload);
        }

        // Dangling symlink
        {
            QTemporaryDir temp_dir;
            QVERIFY(temp_dir.isValid());
            InstancePtr inst = makeTestInstance(temp_dir.path());
            QVERIFY(FS::ensureFolderPathExists(inst->gameRoot()));
            const QString servers_path =
                FS::pathCombine(inst->gameRoot(), u"servers.dat"_s);
            const QString missing_target =
                FS::pathCombine(temp_dir.path(), u"nonexistent.dat"_s);
            QVERIFY(QFile::link(missing_target, servers_path));

            {
                ServersPage page(inst);
                page.openedImpl();
                verifyDamagedState(page, "dangling-symlink");
                page.closedImpl();
            }

            const QFileInfo info(servers_path);
            QVERIFY(info.isSymLink());
            QVERIFY(!info.exists());
        }

        // Symlink loop
        {
            QTemporaryDir temp_dir;
            QVERIFY(temp_dir.isValid());
            InstancePtr inst = makeTestInstance(temp_dir.path());
            QVERIFY(FS::ensureFolderPathExists(inst->gameRoot()));
            const QString servers_path =
                FS::pathCombine(inst->gameRoot(), u"servers.dat"_s);
            QVERIFY(QFile::link(servers_path, servers_path));

            {
                ServersPage page(inst);
                page.openedImpl();
                verifyDamagedState(page, "symlink-loop");
                page.closedImpl();
            }

            const QFileInfo info(servers_path);
            QVERIFY(info.isSymLink());
            QVERIFY(!info.exists());
        }

        // Valid symlink to valid servers.dat
        {
            QTemporaryDir temp_dir;
            QVERIFY(temp_dir.isValid());
            InstancePtr inst = makeTestInstance(temp_dir.path());
            QVERIFY(FS::ensureFolderPathExists(inst->gameRoot()));
            const QString target_path =
                FS::pathCombine(temp_dir.path(), u"shared-servers.dat"_s);
            const QByteArray payload =
                makeServersDatBytes({{u"Shared"_s, u"127.0.0.1:1"_s, 0}});
            QVERIFY(bool(FS::write(target_path, payload)));
            const QString servers_path =
                FS::pathCombine(inst->gameRoot(), u"servers.dat"_s);
            QVERIFY(QFile::link(target_path, servers_path));

            ServersPage page(inst);
            page.openedImpl();
            const PageControls c = findControls(page);
            QVERIFY(c.error_banner->isHidden());
            QCOMPARE(c.view->model()->rowCount(), 1);
            QCOMPARE(c.view->model()->index(0, 0).data().toString(),
                     u"Shared"_s);
            QVERIFY(c.action_add->isEnabled());
            page.closedImpl();
        }
#endif
    }

    void testRecoveryOnReloadAndReopen()
    {
        QTemporaryDir temp_dir;
        QVERIFY(temp_dir.isValid());
        InstancePtr inst = makeTestInstance(temp_dir.path());
        QVERIFY(FS::ensureFolderPathExists(inst->gameRoot()));
        const QString servers_path =
            FS::pathCombine(inst->gameRoot(), u"servers.dat"_s);
        QVERIFY(bool(FS::write(servers_path, QByteArray("CORRUPT"))));

        const QByteArray valid =
            makeServersDatBytes({{u"Recovered"_s, u"127.0.0.1:1"_s, 0}});

        // Recovery via Reload button
        {
            ServersPage page(inst);
            page.openedImpl();
            verifyDamagedState(page, "before-reload");

            QVERIFY(bool(FS::write(servers_path, valid)));
            const PageControls c = findControls(page);
            c.reload_button->click();

            QVERIFY(c.error_banner->isHidden());
            QVERIFY(c.error_label->text().isEmpty());
            QCOMPARE(c.view->model()->rowCount(), 1);
            QCOMPARE(c.view->model()->index(0, 0).data().toString(),
                     u"Recovered"_s);
            QVERIFY(c.action_add->isEnabled());
            page.closedImpl();
        }

        // Recovery via closing and reopening page
        QVERIFY(bool(FS::write(servers_path, QByteArray("CORRUPT_AGAIN"))));
        {
            ServersPage page(inst);
            page.openedImpl();
            verifyDamagedState(page, "before-reopen");
            page.closedImpl();

            QVERIFY(bool(FS::write(servers_path, valid)));
            page.openedImpl();

            const PageControls c = findControls(page);
            QVERIFY(c.error_banner->isHidden());
            QCOMPARE(c.view->model()->rowCount(), 1);
            QCOMPARE(c.view->model()->index(0, 0).data().toString(),
                     u"Recovered"_s);
            QVERIFY(c.action_add->isEnabled());
            page.closedImpl();
        }
    }

    void testBackupAndResetNeverClobbersExistingBackups()
    {
        QTemporaryDir temp_dir;
        QVERIFY(temp_dir.isValid());
        InstancePtr inst = makeTestInstance(temp_dir.path());
        QVERIFY(FS::ensureFolderPathExists(inst->gameRoot()));
        const QString servers_path =
            FS::pathCombine(inst->gameRoot(), u"servers.dat"_s);
        const QString bak0_path = QString(servers_path + u".bak"_s);
        const QString bak1_path = QString(servers_path + u".bak.1"_s);
        const QString bak2_path = QString(servers_path + u".bak.2"_s);

        const QByteArray damaged_bytes("BROKEN_PAYLOAD");
        const QByteArray existing_bak("EXISTING_BACKUP_DO_NOT_CLOBBER");
        QVERIFY(bool(FS::write(servers_path, damaged_bytes)));
        QVERIFY(bool(FS::write(bak0_path, existing_bak)));
#ifndef Q_OS_WIN32
        const QString missing_target =
            FS::pathCombine(temp_dir.path(), u"missing-bak-target"_s);
        QVERIFY(QFile::link(missing_target, bak1_path));
#endif

        ServersPage page(inst);
        page.openedImpl();
        verifyDamagedState(page, "before-backup-reset");
        const PageControls c = findControls(page);

        // Answering No keeps damaged file intact
        {
            MessageBoxResponder responder(QMessageBox::No);
            QTimer::singleShot(0, &responder, &MessageBoxResponder::respond);
            c.backup_reset_button->click();
            QCOMPARE(responder.handledCount(), 1);
            verifyDamagedState(page, "after-backup-cancel");
            const auto still_there = FS::read(servers_path);
            QVERIFY(bool(still_there));
            QCOMPARE(still_there.value(), damaged_bytes);
        }

        // Answering Yes moves damaged file to next unused backup slot
        {
            MessageBoxResponder responder(QMessageBox::Yes);
            QTimer::singleShot(0, &responder, &MessageBoxResponder::respond);
            c.backup_reset_button->click();
            QCOMPARE(responder.handledCount(), 1);
        }

        QVERIFY(c.error_banner->isHidden());
        QVERIFY(c.action_add->isEnabled());
        QCOMPARE(c.view->model()->rowCount(), 0);
        QVERIFY(!QFileInfo::exists(servers_path));

        const auto bak0_after = FS::read(bak0_path);
        QVERIFY(bool(bak0_after));
        QCOMPARE(bak0_after.value(), existing_bak);
#ifndef Q_OS_WIN32
        QVERIFY(QFileInfo(bak1_path).isSymLink());
        QVERIFY(!QFileInfo(bak1_path).exists());
        const auto moved = FS::read(bak2_path);
        QVERIFY(bool(moved));
        QCOMPARE(moved.value(), damaged_bytes);
#else
        const auto moved = FS::read(bak1_path);
        QVERIFY(bool(moved));
        QCOMPARE(moved.value(), damaged_bytes);
#endif

        // Adding a new server after reset saves cleanly
        c.action_add->trigger();
        c.name_line->setText(u"Fresh"_s);
        Q_EMIT c.name_line->textEdited(u"Fresh"_s);
        page.closedImpl();

        const auto fresh_raw = FS::read(servers_path);
        QVERIFY(bool(fresh_raw));
        const auto parsed = NBT::parse(fresh_raw.value());
        QVERIFY(bool(parsed));
    }

    void testSaveErrorSurfacedAndRecovered()
    {
        QTemporaryDir temp_dir;
        QVERIFY(temp_dir.isValid());
        InstancePtr inst = makeTestInstance(temp_dir.path());
        QVERIFY(FS::ensureFolderPathExists(inst->gameRoot()));
        const QString servers_path =
            FS::pathCombine(inst->gameRoot(), u"servers.dat"_s);
        const QByteArray initial =
            makeServersDatBytes({{u"Before"_s, u"127.0.0.1:1"_s, 0}});
        QVERIFY(bool(FS::write(servers_path, initial)));

        ServersPage page(inst);
        page.show();
        page.openedImpl();
        const PageControls c = findControls(page);
        QVERIFY(c.error_banner->isHidden());
        QCOMPARE(c.view->model()->rowCount(), 1);

        c.view->selectionModel()->setCurrentIndex(
            c.view->model()->index(0, 0), QItemSelectionModel::SelectCurrent |
                                              QItemSelectionModel::Clear |
                                              QItemSelectionModel::Rows);
        c.name_line->setText(u"After"_s);
        Q_EMIT c.name_line->textEdited(u"After"_s);

        // Replace servers.dat with a directory so QSaveFile::commit fails even
        // when running with elevated permissions.
        QVERIFY(QFile::remove(servers_path));
        QVERIFY(FS::ensureFolderPathExists(servers_path));

        // closedImpl flushes immediately via saveNow()
        page.closedImpl();

        QVERIFY(!c.error_banner->isHidden());
        QVERIFY(!c.error_label->text().isEmpty());
        QVERIFY(!c.retry_save_button->isHidden());
        QVERIFY(c.retry_save_button->isEnabled());
        QVERIFY(c.reload_button->isHidden());
        QVERIFY(c.backup_reset_button->isHidden());

        // Save timer must not loop indefinitely after a failed save.
        const auto model_timers = c.view->model()->findChildren<QTimer*>(
            QString(), Qt::FindDirectChildrenOnly);
        bool found_save_timer = false;
        for (const QTimer* timer : model_timers)
        {
            if (timer->interval() == 5000)
            {
                found_save_timer = true;
                QVERIFY(!timer->isActive());
            }
        }
        QVERIFY(found_save_timer);

        // Remove blocking directory and retry save via banner button.
        QVERIFY(QDir().rmdir(servers_path));
        c.retry_save_button->click();

        QVERIFY(c.error_banner->isHidden());
        QVERIFY(c.error_label->text().isEmpty());

        const auto saved_raw = FS::read(servers_path);
        QVERIFY(bool(saved_raw));
        const auto parsed = NBT::parse(saved_raw.value());
        QVERIFY(bool(parsed));
        const NBT::Tag* list_tag = parsed.value().m_compound.find("servers");
        QVERIFY(list_tag != nullptr && list_tag->asList() != nullptr);
        QCOMPARE(list_tag->asList()->m_elements.size(), size_t{1});
        QCOMPARE(list_tag->asList()
                     ->m_elements[0]
                     .asCompound()
                     ->find("name", NBT::TagType::String)
                     ->asString(),
                 u"After"_s);
    }

    void testRunningStateAndAccessibilityAndLayout()
    {
        QTemporaryDir temp_dir;
        QVERIFY(temp_dir.isValid());
        InstancePtr inst = makeTestInstance(temp_dir.path());
        QVERIFY(FS::ensureFolderPathExists(inst->gameRoot()));
        const QString servers_path =
            FS::pathCombine(inst->gameRoot(), u"servers.dat"_s);
        QVERIFY(bool(FS::write(servers_path, QByteArray("DAMAGED"))));

        ServersPage page(inst);
        page.show();
        page.openedImpl();
        const PageControls c = findControls(page);

        QVERIFY(!c.error_banner->isHidden());
        QVERIFY(c.backup_reset_button->isEnabled());
        QCOMPARE(c.error_label->textFormat(), Qt::PlainText);
        QVERIFY(c.error_label->wordWrap());
        QVERIFY2(page.minimumSizeHint().width() < 600,
                 qPrintable(QString::number(page.minimumSizeHint().width())));

        const auto banner_buttons =
            c.error_banner->findChildren<QAbstractButton*>();
        QVERIFY(!banner_buttons.isEmpty());
        for (QAbstractButton* button : banner_buttons)
        {
            QAccessibleInterface* iface =
                QAccessible::queryAccessibleInterface(button);
            QVERIFY(iface != nullptr);
            QVERIFY2(!iface->text(QAccessible::Name).trimmed().isEmpty(),
                     qPrintable(button->objectName()));
        }

        // Running state disables backup-and-reset; stopping re-enables it
        // while keeping edits disabled because servers.dat is still damaged.
        inst->setRunning(true);
        QVERIFY(!c.backup_reset_button->isEnabled());
        QVERIFY(!c.action_add->isEnabled());
        QVERIFY(c.reload_button->isEnabled());

        inst->setRunning(false);
        QVERIFY(c.backup_reset_button->isEnabled());
        QVERIFY(!c.action_add->isEnabled());
        page.closedImpl();
    }

    void testBrokenGameFolderDisablesBackupAndFailsReset()
    {
        // Regular file at .minecraft disables/hides Back Up and Reset on load.
        {
            QTemporaryDir temp_dir;
            QVERIFY(temp_dir.isValid());
            InstancePtr inst = makeTestInstance(temp_dir.path());
            const QByteArray marker("NOT_A_DIRECTORY");
            QVERIFY(bool(FS::write(inst->gameRoot(), marker)));

            ServersPage page(inst);
            page.show();
            page.openedImpl();
            const PageControls c = findControls(page);

            QVERIFY(!c.error_banner->isHidden());
            QVERIFY(!c.error_label->text().isEmpty());
            QVERIFY(!c.reload_button->isHidden());
            QVERIFY(c.reload_button->isEnabled());
            QVERIFY(c.backup_reset_button->isHidden());
            QVERIFY(!c.backup_reset_button->isEnabled());
            QVERIFY(c.retry_save_button->isHidden());
            QVERIFY(!c.action_add->isEnabled());
            QVERIFY(!c.name_line->isEnabled());
            page.closedImpl();

            const auto after = FS::read(inst->gameRoot());
            QVERIFY(bool(after));
            QCOMPARE(after.value(), marker);
        }

        // Game folder replaced with a regular file after damaged load:
        // backupAndReset() must report an error instead of silently succeeding.
        {
            QTemporaryDir temp_dir;
            QVERIFY(temp_dir.isValid());
            InstancePtr inst = makeTestInstance(temp_dir.path());
            QVERIFY(FS::ensureFolderPathExists(inst->gameRoot()));
            const QString servers_path =
                FS::pathCombine(inst->gameRoot(), u"servers.dat"_s);
            QVERIFY(bool(FS::write(servers_path, QByteArray("DAMAGED"))));

            ServersPage page(inst);
            page.show();
            page.openedImpl();
            const PageControls c = findControls(page);
            QVERIFY(!c.backup_reset_button->isHidden());
            QVERIFY(c.backup_reset_button->isEnabled());

            QVERIFY(QFile::remove(servers_path));
            QVERIFY(QDir().rmdir(inst->gameRoot()));
            QVERIFY(bool(FS::write(inst->gameRoot(), QByteArray("FILE"))));

            MessageBoxResponder responder(
                QList<QMessageBox::StandardButton>{QMessageBox::Yes,
                                                   QMessageBox::Ok});
            QTimer::singleShot(0, &responder, &MessageBoxResponder::respond);
            c.backup_reset_button->click();

            QCOMPARE(responder.handledCount(), 2);
            QCOMPARE(responder.iconAt(0), QMessageBox::Question);
            QCOMPARE(responder.iconAt(1), QMessageBox::Warning);
            QVERIFY(!c.error_banner->isHidden());
            QVERIFY(c.backup_reset_button->isHidden());
            QVERIFY(!c.backup_reset_button->isEnabled());
            QVERIFY(!c.action_add->isEnabled());
            page.closedImpl();
        }

#ifndef Q_OS_WIN32
        // Broken symlink at .minecraft disables/hides Back Up and Reset on
        // load, and fails backupAndReset() if swapped in after load.
        {
            QTemporaryDir temp_dir;
            QVERIFY(temp_dir.isValid());
            InstancePtr inst = makeTestInstance(temp_dir.path());
            const QString missing_target =
                FS::pathCombine(temp_dir.path(), u"missing-game-dir"_s);
            QVERIFY(QFile::link(missing_target, inst->gameRoot()));

            ServersPage page(inst);
            page.show();
            page.openedImpl();
            const PageControls c = findControls(page);

            QVERIFY(!c.error_banner->isHidden());
            QVERIFY(!c.error_label->text().isEmpty());
            QVERIFY(!c.reload_button->isHidden());
            QVERIFY(c.reload_button->isEnabled());
            QVERIFY(c.backup_reset_button->isHidden());
            QVERIFY(!c.backup_reset_button->isEnabled());
            QVERIFY(!c.action_add->isEnabled());
            page.closedImpl();

            const QFileInfo info(inst->gameRoot());
            QVERIFY(info.isSymLink());
            QVERIFY(!info.exists());
        }

        {
            QTemporaryDir temp_dir;
            QVERIFY(temp_dir.isValid());
            InstancePtr inst = makeTestInstance(temp_dir.path());
            QVERIFY(FS::ensureFolderPathExists(inst->gameRoot()));
            const QString servers_path =
                FS::pathCombine(inst->gameRoot(), u"servers.dat"_s);
            QVERIFY(bool(FS::write(servers_path, QByteArray("DAMAGED"))));

            ServersPage page(inst);
            page.show();
            page.openedImpl();
            const PageControls c = findControls(page);
            QVERIFY(c.backup_reset_button->isEnabled());

            QVERIFY(QFile::remove(servers_path));
            QVERIFY(QDir().rmdir(inst->gameRoot()));
            const QString missing_target =
                FS::pathCombine(temp_dir.path(), u"missing-game-dir-race"_s);
            QVERIFY(QFile::link(missing_target, inst->gameRoot()));

            MessageBoxResponder responder(
                QList<QMessageBox::StandardButton>{QMessageBox::Yes,
                                                   QMessageBox::Ok});
            QTimer::singleShot(0, &responder, &MessageBoxResponder::respond);
            c.backup_reset_button->click();

            QCOMPARE(responder.handledCount(), 2);
            QCOMPARE(responder.iconAt(0), QMessageBox::Question);
            QCOMPARE(responder.iconAt(1), QMessageBox::Warning);
            QVERIFY(!c.error_banner->isHidden());
            QVERIFY(c.backup_reset_button->isHidden());
            QVERIFY(!c.backup_reset_button->isEnabled());
            QVERIFY(!c.action_add->isEnabled());
            page.closedImpl();
        }
#endif
    }

    void testUnsearchableGameDirFailsBackupPromptly()
    {
#ifdef Q_OS_WIN32
        QSKIP("POSIX symlink loop and 0000 directory permissions test");
#else
        // Symlink-loop game folder hides Back Up and Reset on initial load.
        {
            QTemporaryDir temp_dir;
            QVERIFY(temp_dir.isValid());
            InstancePtr inst = makeTestInstance(temp_dir.path());
            QVERIFY(QFile::link(inst->gameRoot(), inst->gameRoot()));

            ServersPage page(inst);
            page.show();
            page.openedImpl();
            const PageControls c = findControls(page);

            QVERIFY(!c.error_banner->isHidden());
            QVERIFY(!c.reload_button->isHidden());
            QVERIFY(c.backup_reset_button->isHidden());
            QVERIFY(!c.backup_reset_button->isEnabled());
            QVERIFY(!c.action_add->isEnabled());
            page.closedImpl();
        }

        // Symlink-loop game folder swapped in after damaged load: preview and
        // backupAndReset() must fail promptly without 10,000 failing syscalls.
        {
            QTemporaryDir temp_dir;
            QVERIFY(temp_dir.isValid());
            InstancePtr inst = makeTestInstance(temp_dir.path());
            QVERIFY(FS::ensureFolderPathExists(inst->gameRoot()));
            const QString servers_path =
                FS::pathCombine(inst->gameRoot(), u"servers.dat"_s);
            QVERIFY(bool(FS::write(servers_path, QByteArray("DAMAGED"))));

            ServersPage page(inst);
            page.show();
            page.openedImpl();
            const PageControls c = findControls(page);
            QVERIFY(c.backup_reset_button->isEnabled());

            QVERIFY(QFile::remove(servers_path));
            QVERIFY(QDir().rmdir(inst->gameRoot()));
            QVERIFY(QFile::link(inst->gameRoot(), inst->gameRoot()));

            MessageBoxResponder responder(
                QList<QMessageBox::StandardButton>{QMessageBox::Yes,
                                                   QMessageBox::Ok});
            QTimer::singleShot(0, &responder, &MessageBoxResponder::respond);
            QElapsedTimer elapsed;
            elapsed.start();
            c.backup_reset_button->click();

            QCOMPARE(responder.handledCount(), 2);
            QCOMPARE(responder.iconAt(0), QMessageBox::Question);
            QCOMPARE(responder.iconAt(1), QMessageBox::Warning);
            QVERIFY2(elapsed.elapsed() < 2000,
                     qPrintable(QString::number(elapsed.elapsed())));
            page.closedImpl();
        }

        // chmod 000 game folder (skip when running as root, which bypasses 0000)
        if (::geteuid() != 0)
        {
            QTemporaryDir temp_dir;
            QVERIFY(temp_dir.isValid());
            InstancePtr inst = makeTestInstance(temp_dir.path());
            QVERIFY(FS::ensureFolderPathExists(inst->gameRoot()));
            const QString servers_path =
                FS::pathCombine(inst->gameRoot(), u"servers.dat"_s);
            QVERIFY(bool(FS::write(servers_path, QByteArray("DAMAGED"))));

            const QFileDevice::Permissions orig_perms =
                QFile::permissions(inst->gameRoot());
            const RestorePermissionsGuard restore_guard{inst->gameRoot(),
                                                        orig_perms};

            // Initial load on 0000 game dir hides Back Up and Reset.
            QVERIFY(QFile::setPermissions(inst->gameRoot(),
                                          QFileDevice::Permissions{}));
            {
                ServersPage page(inst);
                page.show();
                page.openedImpl();
                const PageControls c = findControls(page);
                QVERIFY(!c.error_banner->isHidden());
                QVERIFY(c.backup_reset_button->isHidden());
                QVERIFY(!c.backup_reset_button->isEnabled());
                QVERIFY(!c.action_add->isEnabled());
                page.closedImpl();
            }

            // Damaged load followed by chmod 000 on game dir: clicking Back Up
            // and Reset must fail promptly without 10,000 EACCES syscalls.
            QVERIFY(QFile::setPermissions(inst->gameRoot(), orig_perms));
            {
                ServersPage page(inst);
                page.show();
                page.openedImpl();
                const PageControls c = findControls(page);
                QVERIFY(c.backup_reset_button->isEnabled());

                QVERIFY(QFile::setPermissions(inst->gameRoot(),
                                              QFileDevice::Permissions{}));

                MessageBoxResponder responder(
                    QList<QMessageBox::StandardButton>{QMessageBox::Yes,
                                                       QMessageBox::Ok});
                QTimer::singleShot(0, &responder,
                                   &MessageBoxResponder::respond);
                QElapsedTimer elapsed;
                elapsed.start();
                c.backup_reset_button->click();

                QCOMPARE(responder.handledCount(), 2);
                QCOMPARE(responder.iconAt(0), QMessageBox::Question);
                QCOMPARE(responder.iconAt(1), QMessageBox::Warning);
                QVERIFY2(elapsed.elapsed() < 2000,
                         qPrintable(QString::number(elapsed.elapsed())));
                page.closedImpl();
            }
        }
#endif
    }

    void testIconAndDecorationRoleUnderPlainQApplication()
    {
        QTemporaryDir temp_dir;
        QVERIFY(temp_dir.isValid());
        InstancePtr inst = makeTestInstance(temp_dir.path());
        const QString servers_path =
            FS::pathCombine(inst->gameRoot(), u"servers.dat"_s);
        QVERIFY(bool(FS::write(
            servers_path, makeServersDatBytes({{u"Test"_s, u"1.2.3.4"_s}}))));

        ServersPage page(inst);
        page.openedImpl();

        // Under plain QApplication (not PolyMC's Application subclass), both
        // icon() and Qt::DecorationRole must return a null QIcon safely without
        // downcasting QCoreApplication::instance() to Application*.
        QVERIFY(page.icon().isNull());
        const PageControls c = findControls(page);
        QCOMPARE(c.view->model()->rowCount(), 1);
        const QVariant deco =
            c.view->model()->data(c.view->model()->index(0, 0), Qt::DecorationRole);
        QVERIFY(deco.value<QIcon>().isNull());
        page.closedImpl();
    }

    void testApplyFlushesAndHandlesSaveFailureCancelAndDiscard()
    {
        QTemporaryDir temp_dir;
        QVERIFY(temp_dir.isValid());
        InstancePtr inst = makeTestInstance(temp_dir.path());
        const QString servers_path =
            FS::pathCombine(inst->gameRoot(), u"servers.dat"_s);
        QVERIFY(bool(FS::write(
            servers_path,
            makeServersDatBytes({{u"Initial"_s, u"initial.example"_s}}))));

        ServersPage page(inst);
        page.show();
        page.openedImpl();
        const PageControls c = findControls(page);
        QCOMPARE(c.view->model()->rowCount(), 1);

        // 1. Clean edit flushed synchronously by apply().
        c.action_add->trigger();
        QCOMPARE(c.view->model()->rowCount(), 2);
        QVERIFY(page.apply());
        QVERIFY(c.error_banner->isHidden());

        // 2. Replace servers.dat with a directory so saving fails.
        QVERIFY(QFile::remove(servers_path));
        QVERIFY(FS::ensureFolderPathExists(servers_path));
        QVERIFY(bool(FS::write(FS::pathCombine(servers_path, u"blocker"_s),
                               QByteArray("x"))));

        c.action_add->trigger();
        QCOMPARE(c.view->model()->rowCount(), 3);

        // 2a. User clicks Cancel: apply() returns false, keeping edits & banner.
        {
            MessageBoxResponder responder(
                QList<QMessageBox::StandardButton>{QMessageBox::Cancel});
            QTimer::singleShot(0, &responder, &MessageBoxResponder::respond);
            QVERIFY(!page.apply());
            QCOMPARE(responder.handledCount(), 1);
            QCOMPARE(responder.iconAt(0), QMessageBox::Warning);
            QCOMPARE(c.view->model()->rowCount(), 3);
            QVERIFY(!c.error_banner->isHidden());
        }

        // Restore valid servers.dat with 1 server on disk, then trigger Discard
        // on a failing save (still blocked first -> wait: keep blocker so save
        // fails, then Discard reloads and clears phantom 3-row state).
        {
            MessageBoxResponder responder(
                QList<QMessageBox::StandardButton>{QMessageBox::Discard});
            QTimer::singleShot(0, &responder, &MessageBoxResponder::respond);
            QVERIFY(page.apply());
            QCOMPARE(responder.handledCount(), 1);
            // Reloading against the directory blocker resets phantom edits.
            QCOMPARE(c.view->model()->rowCount(), 0);
        }

        page.closedImpl();
    }
};

int main(int argc, char* argv[])
{
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
    {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }
    QApplication app(argc, argv);
    ServersPageTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "ServersPage_test.moc"
