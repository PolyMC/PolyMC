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

#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include "JavaCommon.h"
#include "LaunchController.h"
#include "launch/LaunchStep.h"
#include "launch/LaunchTask.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/auth/AccountData.h"
#include "minecraft/auth/AccountList.h"
#include "minecraft/auth/AccountTask.h"
#include "minecraft/auth/MinecraftAccount.h"
#include "settings/SettingsObject.h"

using namespace Qt::StringLiterals;

namespace
{
MinecraftAccountPtr makeMsaAccount(const QString& profile_id,
                                   const QString& profile_name,
                                   const QString& gamertag, bool owns_mc,
                                   AccountState state)
{
    auto account = MinecraftAccount::createBlankMSA();
    auto* data = account->accountData();
    data->accountState = state;
    data->minecraftEntitlement.ownsMinecraft = owns_mc;
    data->minecraftEntitlement.canPlayMinecraft = owns_mc;
    data->minecraftEntitlement.validity = Validity::Certain;
    if (!gamertag.isEmpty())
    {
        data->xboxApiToken.extra[u"gtg"_s] = gamertag;
    }
    if (!profile_id.isEmpty())
    {
        data->minecraftProfile.id = profile_id;
        data->minecraftProfile.name = profile_name;
        data->minecraftProfile.validity = Validity::Certain;
    }
    data->yggdrasilToken.token = u"secret-access-token"_s;
    data->yggdrasilToken.validity = Validity::Certain;
    data->validity_ = Validity::Certain;
    return account;
}

InstancePtr makeTestInstance(const QTemporaryDir& dir,
                             const QString& mc_version,
                             const QString& jvm_args = QString())
{
    const QString root = dir.path();
    if (!mc_version.isEmpty())
    {
        QFile pack_file(QDir(root).filePath(u"mmc-pack.json"_s));
        if (pack_file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        {
            const QByteArray json =
                uR"({
  "formatVersion": 1,
  "components": [
    {
      "uid": "net.minecraft",
      "version": "%1",
      "important": true
    }
  ]
})"_s
                    .arg(mc_version)
                    .toUtf8();
            pack_file.write(json);
            pack_file.close();
        }
    }

    auto global_settings =
        std::make_shared<SettingsObject>(QDir(root).filePath(u"global.cfg"_s));
    global_settings->registerSetting(u"JvmArgs"_s, QString());
    global_settings->registerSetting(u"ConsoleMaxLines"_s, 1000);
    global_settings->registerSetting(u"ConsoleOverflowStop"_s, false);

    auto inst_settings = std::make_shared<SettingsObject>(
        QDir(root).filePath(u"instance.cfg"_s));

    auto instance = std::make_shared<MinecraftInstance>(
        global_settings, inst_settings, root);
    if (!jvm_args.isEmpty())
    {
        instance->settings()->set(u"OverrideJavaArgs"_s, true);
        instance->settings()->set(u"JvmArgs"_s, jvm_args);
    }
    return instance;
}

class SyncAbortLaunchStep final : public LaunchStep
{
    Q_OBJECT
public:
    enum class AbortMode
    {
        SyncFailReturnTrue,
        RefuseReturnFalse,
        SyncFailReturnFalse,
    };

    explicit SyncAbortLaunchStep(LaunchTask* parent,
                                 AbortMode mode = AbortMode::SyncFailReturnTrue)
        : LaunchStep(parent), m_mode(mode)
    {
    }

    void executeTask() override
    {
        // Stays running until aborted.
    }

    bool canAbort() const override
    {
        return true;
    }

    bool abort() override
    {
        switch (m_mode)
        {
            case AbortMode::SyncFailReturnTrue:
                emitFailed(u"Aborted synchronously."_s);
                return true;
            case AbortMode::RefuseReturnFalse:
                return false;
            case AbortMode::SyncFailReturnFalse:
                emitFailed(u"Failed to abort all subtasks."_s);
                return false;
        }
        return false;
    }

    void finishAsGameAborted()
    {
        m_parent->setProcessCrashed(false);
        m_parent->setGameAborted(true);
        emitFailed(u"Game crashed."_s);
    }

    void emitReadyForLaunchSignal()
    {
        Q_EMIT readyForLaunch();
    }

private:
    AbortMode m_mode = AbortMode::SyncFailReturnTrue;
};

class DestroyingAbortObserver final : public QObject
{
    Q_OBJECT
public:
    explicit DestroyingAbortObserver(LaunchTask*& raw_owner)
        : m_raw_owner(raw_owner)
    {
    }

    bool m_saw_failed = false;
    bool m_was_aborted_in_slot = false;

public Q_SLOTS:
    void onFailed(QString /*reason*/)
    {
        m_saw_failed = true;
        m_was_aborted_in_slot = m_raw_owner && m_raw_owner->wasAborted();
    }

    void onFinished()
    {
        delete m_raw_owner;
        m_raw_owner = nullptr;
    }

private:
    LaunchTask*& m_raw_owner;
};

class RefreshAbortObserver final : public QObject
{
    Q_OBJECT
public:
    explicit RefreshAbortObserver(LaunchController* controller)
        : m_controller(controller)
    {
    }

    bool m_triggered = false;
    bool m_abort_returned = false;

public Q_SLOTS:
    void onStarted()
    {
        m_triggered = true;
        if (m_controller)
        {
            m_abort_returned = m_controller->abort();
        }
    }

private:
    LaunchController* m_controller = nullptr;
};
}  // namespace

class LaunchControllerTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void test_validateJVMArgsValid()
    {
        QVERIFY(JavaCommon::validateJVMArgs(QString()));
        QVERIFY(JavaCommon::validateJVMArgs(
            u"-XX:+UseG1GC -XX:+UnlockExperimentalVMOptions"_s));
    }

    void test_validateJVMArgsInvalid_data()
    {
        QTest::addColumn<QString>("args");

        QTest::newRow("Xmx") << u"-Xmx2G"_s;
        QTest::newRow("Xms") << u"-Xms512M"_s;
        QTest::newRow("PermSize") << u"-XX:PermSize=128m"_s;
        QTest::newRow("MaxHeapSize") << u"-XX:MaxHeapSize=4G"_s;
        QTest::newRow("InitialHeapSize") << u"-XX:InitialHeapSize=1G"_s;
        QTest::newRow("version flag") << u"-version:1.8"_s;
        QTest::newRow("mixed with valid") << u"-XX:+UseG1GC -Xmx4G"_s;
    }

    void test_validateJVMArgsInvalid()
    {
        QFETCH(QString, args);

        const auto res = JavaCommon::validateJVMArgs(args);
        QVERIFY2(!res, qPrintable(QString(u"Unexpectedly accepted: "_s + args)));
        QVERIFY(!res.error().isEmpty());
    }

    void test_validateOfflinePlayerName()
    {
        QVERIFY(LaunchController::validateOfflinePlayerName(u"Steve"));
        QVERIFY(LaunchController::validateOfflinePlayerName(u"Player_1"));
        QVERIFY(LaunchController::validateOfflinePlayerName(u"A"));
        QVERIFY(LaunchController::validateOfflinePlayerName(u"Name With Space"));

        QVERIFY(!LaunchController::validateOfflinePlayerName(u""));
        QVERIFY(!LaunchController::validateOfflinePlayerName(u"   "));
        QVERIFY(!LaunchController::validateOfflinePlayerName(u"Steve\nEvil"));
        QVERIFY(!LaunchController::validateOfflinePlayerName(u"Steve\rEvil"));
        QVERIFY(!LaunchController::validateOfflinePlayerName(u"Steve\tTab"));
        QVERIFY(!LaunchController::validateOfflinePlayerName(
            QStringView(QString(u"Steve"_s + QChar(0x7f)))));
        QVERIFY(!LaunchController::validateOfflinePlayerName(
            u"Steve\u009b31m"_s));
        QVERIFY(!LaunchController::validateOfflinePlayerName(
            u"Steve\u2028Line"_s));
    }

    void test_resolveAccount()
    {
        AccountList accounts;
        auto msa_steve = makeMsaAccount(u"11111111111111111111111111111111"_s,
                                        u"Steve"_s, u"SteveGT"_s, true,
                                        AccountState::Online);
        auto offline_steve = MinecraftAccount::createOffline(u"Steve"_s);
        auto demo_only = makeMsaAccount(QString(), QString(), u"DemoGamer"_s,
                                        false, AccountState::Online);
        auto unique_alex = makeMsaAccount(u"22222222222222222222222222222222"_s,
                                          u"Alex"_s, u"AlexGT"_s, true,
                                          AccountState::Online);

        accounts.addAccount(msa_steve);
        accounts.addAccount(offline_steve);
        accounts.addAccount(demo_only);
        accounts.addAccount(unique_alex);

        // Empty and missing
        const auto empty_res = LaunchController::resolveAccount(accounts, u"");
        QVERIFY(!empty_res);
        QCOMPARE(empty_res.error().kind,
                 LaunchController::AccountLookupError::NotFound);

        const auto missing_res =
            LaunchController::resolveAccount(accounts, u"Herobrine");
        QVERIFY(!missing_res);
        QCOMPARE(missing_res.error().kind,
                 LaunchController::AccountLookupError::NotFound);

        // Unique profile name
        const auto alex_res =
            LaunchController::resolveAccount(accounts, u"Alex");
        QVERIFY(alex_res);
        QCOMPARE(alex_res.value(), unique_alex);

        // Ambiguous profile name must error, never guess
        const auto ambig_res =
            LaunchController::resolveAccount(accounts, u"Steve");
        QVERIFY(!ambig_res);
        QCOMPARE(ambig_res.error().kind,
                 LaunchController::AccountLookupError::Ambiguous);

        // Profile ID disambiguates cleanly
        const auto msa_by_id = LaunchController::resolveAccount(
            accounts, u"11111111111111111111111111111111");
        QVERIFY(msa_by_id);
        QCOMPARE(msa_by_id.value(), msa_steve);

        const auto offline_by_id = LaunchController::resolveAccount(
            accounts, offline_steve->profileId());
        QVERIFY(offline_by_id);
        QCOMPARE(offline_by_id.value(), offline_steve);

        // Non-owning MSA account matched by gamertag
        const auto demo_by_gt =
            LaunchController::resolveAccount(accounts, u"DemoGamer");
        QVERIFY(demo_by_gt);
        QCOMPARE(demo_by_gt.value(), demo_only);

        // Offline account display string "<Offline>" is not used for lookup
        const auto offline_display_res = LaunchController::resolveAccount(
            accounts, offline_steve->accountDisplayString());
        QVERIFY(!offline_display_res);
        QCOMPARE(offline_display_res.error().kind,
                 LaunchController::AccountLookupError::NotFound);
    }

    void test_supportsDemoLoadsPackProfile()
    {
        {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            auto inst = makeTestInstance(dir, u"1.2.5"_s);
            QVERIFY(!inst->supportsDemo());
        }
        {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            auto inst = makeTestInstance(dir, u"1.3.0"_s);
            QVERIFY(!inst->supportsDemo());
        }
        {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            auto inst = makeTestInstance(dir, u"1.3.1"_s);
            QVERIFY(inst->supportsDemo());
        }
        {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            auto inst = makeTestInstance(dir, u"1.20.4"_s);
            QVERIFY(inst->supportsDemo());
        }
        {
            // cachedVersion takes precedence when present (e.g. custom patch)
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            QFile pack_file(QDir(dir.path()).filePath(u"mmc-pack.json"_s));
            QVERIFY(pack_file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            pack_file.write(R"({
  "formatVersion": 1,
  "components": [
    {
      "uid": "net.minecraft",
      "version": "1.2.5",
      "cachedVersion": "1.19.4",
      "important": true
    }
  ]
})");
            pack_file.close();
            auto inst = makeTestInstance(dir, QString());
            QVERIFY(inst->supportsDemo());
        }
        {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            auto inst = makeTestInstance(dir, QString());
            QVERIFY(!inst->supportsDemo());
        }
    }

    void test_evaluateHeadlessLoginOfflineAccount()
    {
        auto offline = MinecraftAccount::createOffline(u"OfflineBob"_s);

        // Default offline launch preserves account profile name
        const auto d_default = LaunchController::evaluateLogin(
            offline, /*online=*/false, /*demo=*/false, /*supports_demo=*/true,
            QString());
        QCOMPARE(d_default.action,
                 LaunchController::LoginDecision::Action::Ready);
        QVERIFY(d_default.session != nullptr);
        QCOMPARE(d_default.session->status, AuthSession::PlayableOffline);
        QCOMPARE(d_default.session->player_name, u"OfflineBob"_s);
        QVERIFY(!d_default.session->demo);

        // Explicit player name overrides offline session player name
        const auto d_custom = LaunchController::evaluateLogin(
            offline, /*online=*/false, /*demo=*/false, /*supports_demo=*/true,
            u"CustomBob"_s);
        QCOMPARE(d_custom.action,
                 LaunchController::LoginDecision::Action::Ready);
        QCOMPARE(d_custom.session->status, AuthSession::PlayableOffline);
        QCOMPARE(d_custom.session->session, u"-"_s);
        QCOMPARE(d_custom.session->player_name, u"CustomBob"_s);

        // Demo mode on offline account
        const auto d_demo = LaunchController::evaluateLogin(
            offline, /*online=*/false, /*demo=*/true, /*supports_demo=*/true,
            QString());
        QCOMPARE(d_demo.action,
                 LaunchController::LoginDecision::Action::Ready);
        QVERIFY(d_demo.session->demo);

        // Demo mode rejected when instance does not support demo
        const auto d_no_demo = LaunchController::evaluateLogin(
            offline, /*online=*/false, /*demo=*/true, /*supports_demo=*/false,
            QString());
        QCOMPARE(d_no_demo.action,
                 LaunchController::LoginDecision::Action::Failed);
        QCOMPARE(d_no_demo.failure_kind, LaunchController::FailureKind::Launch);

        // Offline player name rejected in online mode
        const auto d_bad_combo = LaunchController::evaluateLogin(
            offline, /*online=*/true, /*demo=*/false, /*supports_demo=*/true,
            u"CustomBob"_s);
        QCOMPARE(d_bad_combo.action,
                 LaunchController::LoginDecision::Action::Failed);
        QCOMPARE(d_bad_combo.failure_kind,
                 LaunchController::FailureKind::Launch);
    }

    void test_evaluateHeadlessLoginMsaRules()
    {
        // Owning MSA Online
        auto owning_online = makeMsaAccount(u"aaaa"_s, u"Alice"_s, u"AliceGT"_s,
                                            true, AccountState::Online);
        {
            const auto d = LaunchController::evaluateLogin(
                owning_online, true, false, true, QString());
            QCOMPARE(d.action,
                     LaunchController::LoginDecision::Action::Ready);
            QCOMPARE(d.session->status, AuthSession::PlayableOnline);
            QCOMPARE(d.session->player_name, u"Alice"_s);
            QVERIFY(!d.session->demo);
        }
        {
            const auto d = LaunchController::evaluateLogin(
                owning_online, false, false, true, u"OfflineAlice"_s);
            QCOMPARE(d.action,
                     LaunchController::LoginDecision::Action::Ready);
            QCOMPARE(d.session->status, AuthSession::PlayableOffline);
            QCOMPARE(d.session->session, u"-"_s);
            QCOMPARE(d.session->player_name, u"OfflineAlice"_s);
            QVERIFY(!d.session->demo);
        }
        {
            const auto d = LaunchController::evaluateLogin(
                owning_online, false, false, true, QString());
            QCOMPARE(d.action,
                     LaunchController::LoginDecision::Action::Ready);
            QCOMPARE(d.session->status, AuthSession::PlayableOffline);
            QCOMPARE(d.session->player_name, u"Alice"_s);
        }
        {
            const auto d = LaunchController::evaluateLogin(
                owning_online, false, true, true, QString());
            QCOMPARE(d.action,
                     LaunchController::LoginDecision::Action::Ready);
            QCOMPARE(d.session->status, AuthSession::PlayableOffline);
            QVERIFY(d.session->demo);
        }

        // Owning MSA Offline: online retries refresh before failing (network),
        // offline succeeds directly
        auto owning_offline = makeMsaAccount(
            u"aaaa"_s, u"Alice"_s, u"AliceGT"_s, true, AccountState::Offline);
        {
            const auto d_retry = LaunchController::evaluateLogin(
                owning_offline, true, false, true, QString(), false, QString(),
                false);
            QCOMPARE(d_retry.action,
                     LaunchController::LoginDecision::Action::NeedsRefresh);

            const auto d_after = LaunchController::evaluateLogin(
                owning_offline, true, false, true, QString(), false,
                u"still offline"_s, true);
            QCOMPARE(d_after.action,
                     LaunchController::LoginDecision::Action::Failed);
            QCOMPARE(d_after.failure_kind,
                     LaunchController::FailureKind::Network);
            QCOMPARE(d_after.error, u"still offline"_s);
        }
        {
            const auto d = LaunchController::evaluateLogin(
                owning_offline, false, false, true, u"LanAlice"_s);
            QCOMPARE(d.action,
                     LaunchController::LoginDecision::Action::Ready);
            QCOMPARE(d.session->status, AuthSession::PlayableOffline);
            QCOMPARE(d.session->player_name, u"LanAlice"_s);
        }

        // Owning MSA without Minecraft profile set up -> UserActionNeeded
        auto no_profile = makeMsaAccount(QString(), QString(), u"NewOwner"_s,
                                         true, AccountState::Online);
        {
            const auto d = LaunchController::evaluateLogin(
                no_profile, true, false, true, QString());
            QCOMPARE(d.action,
                     LaunchController::LoginDecision::Action::Failed);
            QCOMPARE(d.failure_kind,
                     LaunchController::FailureKind::UserActionNeeded);
        }
        {
            const auto d = LaunchController::evaluateLogin(
                no_profile, false, false, true, u"SomeName"_s);
            QCOMPARE(d.action,
                     LaunchController::LoginDecision::Action::Failed);
            QCOMPARE(d.failure_kind,
                     LaunchController::FailureKind::UserActionNeeded);
        }

        // Non-owning MSA: online & offline non-demo MUST fail; demo succeeds
        auto non_owning = makeMsaAccount(QString(), QString(), u"DemoUser"_s,
                                         false, AccountState::Online);
        {
            const auto d = LaunchController::evaluateLogin(
                non_owning, true, false, true, QString());
            QCOMPARE(d.action,
                     LaunchController::LoginDecision::Action::Failed);
            QCOMPARE(d.failure_kind,
                     LaunchController::FailureKind::Authentication);
            QVERIFY(d.error.contains(u"demo"_s, Qt::CaseInsensitive));
        }
        {
            const auto d = LaunchController::evaluateLogin(
                non_owning, false, false, true, u"CrackedTry"_s);
            QCOMPARE(d.action,
                     LaunchController::LoginDecision::Action::Failed);
            QCOMPARE(d.failure_kind,
                     LaunchController::FailureKind::Authentication);
        }
        {
            const auto d = LaunchController::evaluateLogin(
                non_owning, false, true, true, QString());
            QCOMPARE(d.action,
                     LaunchController::LoginDecision::Action::Ready);
            QCOMPARE(d.session->status, AuthSession::PlayableOffline);
            QCOMPARE(d.session->session, u"-"_s);
            QCOMPARE(d.session->player_name, u"Player"_s);
            QVERIFY(d.session->demo);
        }
        {
            // Explicit --offline-name is honored on non-owning MSA demo launches
            const auto d = LaunchController::evaluateLogin(
                non_owning, false, true, true, u"CustomDemo"_s);
            QCOMPARE(d.action,
                     LaunchController::LoginDecision::Action::Ready);
            QCOMPARE(d.session->status, AuthSession::PlayableOffline);
            QCOMPARE(d.session->session, u"-"_s);
            QCOMPARE(d.session->player_name, u"CustomDemo"_s);
            QVERIFY(d.session->demo);
        }
        {
            const auto d = LaunchController::evaluateLogin(
                non_owning, false, true, false, QString());
            QCOMPARE(d.action,
                     LaunchController::LoginDecision::Action::Failed);
            QCOMPARE(d.failure_kind, LaunchController::FailureKind::Launch);
        }

        // Needs refresh before retry, fails after retry
        auto unchecked = makeMsaAccount(u"bbbb"_s, u"Bob"_s, u"BobGT"_s, true,
                                        AccountState::Unchecked);
        {
            const auto d = LaunchController::evaluateLogin(
                unchecked, true, false, true, QString(), false, QString(),
                false);
            QCOMPARE(
                d.action,
                LaunchController::LoginDecision::Action::NeedsRefresh);
        }
        {
            const auto d = LaunchController::evaluateLogin(
                unchecked, true, false, true, QString(), false,
                u"refresh boom"_s, true);
            QCOMPARE(d.action,
                     LaunchController::LoginDecision::Action::Failed);
            QCOMPARE(d.failure_kind,
                     LaunchController::FailureKind::Authentication);
            QCOMPARE(d.error, u"refresh boom"_s);
        }

        // Terminal error states fail for online, offline, and demo
        const AccountState terminal_states[] = {
            AccountState::Expired,
            AccountState::Disabled,
            AccountState::Gone,
        };
        for (const AccountState st : terminal_states)
        {
            auto broken =
                makeMsaAccount(u"cccc"_s, u"Carol"_s, u"CarolGT"_s, true, st);
            for (const bool demo : {false, true})
            {
                const auto d = LaunchController::evaluateLogin(
                    broken, !demo, demo, true, QString());
                QCOMPARE(
                    d.action,
                    LaunchController::LoginDecision::Action::Failed);
                QCOMPARE(d.failure_kind,
                         LaunchController::FailureKind::Authentication);
            }
        }
    }

    void test_headlessControllerValidationAndAccountPolicy()
    {
        // 1. Missing instance
        {
            LaunchController controller;
            controller.setHeadless(true);
            QSignalSpy failed(&controller, &Task::failed);
            controller.start();
            QCOMPARE(failed.count(), 1);
            QCOMPARE(controller.failureKind(),
                     LaunchController::FailureKind::Launch);
        }

        // 2. Invalid JVM args rejected without dialog
        {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            auto inst = makeTestInstance(dir, u"1.20.4"_s, u"-Xmx4G"_s);
            AccountList accounts;

            LaunchController controller;
            controller.setHeadless(true);
            controller.setInstance(inst);
            controller.setAccountList(&accounts);

            QSignalSpy failed(&controller, &Task::failed);
            controller.start();
            QCOMPARE(failed.count(), 1);
            QCOMPARE(controller.failureKind(),
                     LaunchController::FailureKind::Launch);
        }

        // 3. Demo rejected on MC 1.2.5
        {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            auto inst = makeTestInstance(dir, u"1.2.5"_s);
            AccountList accounts;
            auto offline = MinecraftAccount::createOffline(u"Steve"_s);
            accounts.addAccount(offline);
            accounts.setDefaultAccount(offline);

            LaunchController controller;
            controller.setHeadless(true);
            controller.setInstance(inst);
            controller.setAccountList(&accounts);
            controller.setOnline(false);
            controller.setDemo(true);

            QSignalSpy failed(&controller, &Task::failed);
            controller.start();
            QCOMPARE(failed.count(), 1);
            QCOMPARE(controller.failureKind(),
                     LaunchController::FailureKind::Launch);
        }

        // 4. Empty account list fails for online, offline, AND demo
        {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            auto inst = makeTestInstance(dir, u"1.20.4"_s);
            AccountList accounts;

            for (int mode = 0; mode < 3; ++mode)
            {
                LaunchController controller;
                controller.setHeadless(true);
                controller.setInstance(inst);
                controller.setAccountList(&accounts);
                controller.setOnline(mode == 0);
                controller.setDemo(mode == 2);

                QSignalSpy failed(&controller, &Task::failed);
                controller.start();
                QCOMPARE(failed.count(), 1);
                QCOMPARE(controller.failureKind(),
                         LaunchController::FailureKind::Authentication);
            }
        }

        // 5. Accounts exist but no default account -> UserActionNeeded
        {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            auto inst = makeTestInstance(dir, u"1.20.4"_s);
            AccountList accounts;
            accounts.addAccount(MinecraftAccount::createOffline(u"Steve"_s));

            LaunchController controller;
            controller.setHeadless(true);
            controller.setInstance(inst);
            controller.setAccountList(&accounts);
            controller.setOnline(false);

            QSignalSpy failed(&controller, &Task::failed);
            controller.start();
            QCOMPARE(failed.count(), 1);
            QCOMPARE(controller.failureKind(),
                     LaunchController::FailureKind::UserActionNeeded);
        }

        // 6. Instance OverrideAccount selects override over default
        {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            auto inst = makeTestInstance(dir, u"1.20.4"_s);
            AccountList accounts;
            auto default_acc = MinecraftAccount::createOffline(u"DefaultUser"_s);
            auto override_acc = makeMsaAccount(u"override-id"_s, u"Over"_s,
                                               u"OverGT"_s, true,
                                               AccountState::Expired);
            accounts.addAccount(default_acc);
            accounts.addAccount(override_acc);
            accounts.setDefaultAccount(default_acc);

            inst->settings()->set(u"OverrideAccount"_s, true);
            inst->settings()->set(u"OverrideAccountProfileId"_s,
                                  u"override-id"_s);

            LaunchController controller;
            controller.setHeadless(true);
            controller.setInstance(inst);
            controller.setAccountList(&accounts);

            QSignalSpy failed(&controller, &Task::failed);
            controller.start();
            QCOMPARE(failed.count(), 1);
            QCOMPARE(controller.failureKind(),
                     LaunchController::FailureKind::Authentication);
            QVERIFY(controller.failReason().contains(u"expired"_s,
                                                     Qt::CaseInsensitive));
        }

        // 7. Non-owning MSA account cannot launch offline non-demo
        {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            auto inst = makeTestInstance(dir, u"1.20.4"_s);
            AccountList accounts;
            auto non_owning = makeMsaAccount(QString(), QString(),
                                             u"DemoOnly"_s, false,
                                             AccountState::Online);
            accounts.addAccount(non_owning);
            accounts.setDefaultAccount(non_owning);

            LaunchController controller;
            controller.setHeadless(true);
            controller.setInstance(inst);
            controller.setAccountList(&accounts);
            controller.setOnline(false);
            controller.setOfflinePlayerName(u"Attempt"_s);

            QSignalSpy failed(&controller, &Task::failed);
            controller.start();
            QCOMPARE(failed.count(), 1);
            QCOMPARE(controller.failureKind(),
                     LaunchController::FailureKind::Authentication);
        }
    }

    void test_sharedLoginInteractiveAndPreflight()
    {
        // Interactive mode returns GUI dialog actions and shared error texts.
        auto no_profile = makeMsaAccount(QString(), QString(), u"NewOwner"_s,
                                         true, AccountState::Online);
        {
            const auto d = LaunchController::evaluateLogin(
                no_profile, true, false, true, QString(), true);
            QCOMPARE(d.action,
                     LaunchController::LoginDecision::Action::NeedsProfileSetup);
            QVERIFY(d.session != nullptr);
        }

        auto non_owning = makeMsaAccount(QString(), QString(), u"DemoUser"_s,
                                         false, AccountState::Online);
        {
            const auto d = LaunchController::evaluateLogin(
                non_owning, true, false, true, QString(), true);
            QCOMPARE(
                d.action,
                LaunchController::LoginDecision::Action::NeedsDemoConfirmation);
            QVERIFY(d.session != nullptr);
        }

        auto expired = makeMsaAccount(u"eeee"_s, u"Eve"_s, u"EveGT"_s, true,
                                      AccountState::Expired);
        {
            const auto d_gui = LaunchController::evaluateLogin(
                expired, true, false, true, QString(), true);
            const auto d_cli = LaunchController::evaluateLogin(
                expired, true, false, true, QString(), false);
            QCOMPARE(d_gui.action,
                     LaunchController::LoginDecision::Action::Failed);
            QCOMPARE(d_gui.error, d_cli.error);
            QVERIFY(!d_gui.dialog_title.isEmpty());
        }

        // Preflight rejects running instances and validates JVM args + account
        // in one shared check.
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto inst = makeTestInstance(dir, u"1.20.4"_s);
        AccountList accounts;
        auto offline = MinecraftAccount::createOffline(u"Steve"_s);
        accounts.addAccount(offline);
        accounts.setDefaultAccount(offline);

        inst->setRunning(true);
        const auto running_res = LaunchController::validateNonInteractiveLaunch(
            *inst, &accounts, nullptr, false, false, QString(), true);
        QVERIFY(!running_res);
        QVERIFY(running_res.error().already_running);
        inst->setRunning(false);

        const auto ok_res = LaunchController::validateNonInteractiveLaunch(
            *inst, &accounts, nullptr, false, false, QString(), true);
        QVERIFY(ok_res);
        QCOMPARE(ok_res.value(), offline);
    }

    void test_launchTaskHeadlessAndLogCensoring()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto inst = makeTestInstance(dir, u"1.20.4"_s);
        auto task = LaunchTask::create(inst);

        QVERIFY(!task->isHeadless());
        task->setHeadless(true);
        QVERIFY(task->isHeadless());

        QMap<QString, QString> filter;
        filter.insert(u"super-secret-token"_s, u"<ACCESS TOKEN>"_s);
        filter.insert(u"deadbeefuuid"_s, u"<PROFILE ID>"_s);
        task->setCensorFilter(filter);

        QSignalSpy log_spy(task.get(), &LaunchTask::logLineAdded);
        task->onLogLine(
            u"Logging in with super-secret-token for deadbeefuuid"_s,
            MessageLevel::StdOut);

        QCOMPARE(log_spy.count(), 1);
        const QString logged = log_spy.at(0).at(0).toString();
        QVERIFY(!logged.contains(u"super-secret-token"_s));
        QVERIFY(!logged.contains(u"deadbeefuuid"_s));
        QVERIFY(logged.contains(u"<ACCESS TOKEN>"_s));
        QVERIFY(logged.contains(u"<PROFILE ID>"_s));

        QSignalSpy started_spy(task.get(), &LaunchTask::gameStarted);
        QVERIFY(!task->gameLaunched());
        task->setPid(4242);
        task->markGameLaunched();
        QVERIFY(task->gameLaunched());
        QCOMPARE(started_spy.count(), 1);
        QCOMPARE(started_spy.at(0).at(0).toLongLong(), qint64{4242});
    }

    void test_launchTaskSyncAbortSafeWhenDestroyedInFailedSlot()
    {
        // C2: step->abort() synchronously emits failed -> slot synchronously
        // destroys LaunchTask before abort() returns. Must not UAF, must report
        // wasAborted() == true inside the slot, and must not mark crashed.
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto inst = makeTestInstance(dir, u"1.20.4"_s);
        auto task = LaunchTask::create(inst);
        LaunchTask* raw_task = task.release();
        const QPointer<LaunchTask> watcher(raw_task);
        auto step = makeUniqueQObjectPtr<SyncAbortLaunchStep>(
            raw_task, SyncAbortLaunchStep::AbortMode::SyncFailReturnTrue);
        raw_task->appendStep(std::move(step));

        DestroyingAbortObserver observer(raw_task);
        QObject::connect(raw_task, &Task::failed, &observer,
                         &DestroyingAbortObserver::onFailed);
        QObject::connect(raw_task, &Task::finished, &observer,
                         &DestroyingAbortObserver::onFinished);

        raw_task->start();
        QVERIFY(raw_task->isRunning());
        QVERIFY(raw_task->abort());
        QVERIFY(observer.m_saw_failed);
        QVERIFY(observer.m_was_aborted_in_slot);
        QVERIFY(raw_task == nullptr);
        QVERIFY(watcher.isNull());
        QVERIFY(!inst->hasCrashed());
        QVERIFY(!inst->isRunning());
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

        // When step->abort() returns false without finishing LaunchTask,
        // LaunchTask restores prior state and sets m_abort_pending.
        auto task2 = LaunchTask::create(inst);
        auto stubborn = makeUniqueQObjectPtr<SyncAbortLaunchStep>(
            task2.get(), SyncAbortLaunchStep::AbortMode::RefuseReturnFalse);
        task2->appendStep(std::move(stubborn));
        task2->start();
        QVERIFY(!task2->abort());
        QVERIFY(!task2->wasAborted());
        QVERIFY(task2->canAbort());

        // When step->abort() synchronously finishes LaunchTask and returns
        // false (as ConcurrentTask::abort() can), LaunchTask must stay
        // finished/aborted and must not restore Running state.
        auto task3 = LaunchTask::create(inst);
        auto fail_false = makeUniqueQObjectPtr<SyncAbortLaunchStep>(
            task3.get(), SyncAbortLaunchStep::AbortMode::SyncFailReturnFalse);
        task3->appendStep(std::move(fail_false));
        task3->start();
        QVERIFY(!task3->abort());
        QVERIFY(task3->isFinished());
        QVERIFY(task3->wasAborted());
        QVERIFY(!task3->canAbort());
        QVERIFY(!inst->hasCrashed());
        QVERIFY(!inst->isRunning());

        // Graceful game stop (m_game_aborted == true) must not mark the
        // instance as crashed when LaunchTask emits failed.
        auto task4 = LaunchTask::create(inst);
        auto graceful = makeUniqueQObjectPtr<SyncAbortLaunchStep>(
            task4.get(), SyncAbortLaunchStep::AbortMode::RefuseReturnFalse);
        SyncAbortLaunchStep* graceful_raw = graceful.get();
        task4->appendStep(std::move(graceful));
        task4->start();
        graceful_raw->finishAsGameAborted();
        QVERIFY(task4->isFinished());
        QVERIFY(task4->gameAborted());
        QVERIFY(!inst->hasCrashed());
        QVERIFY(!inst->isRunning());

        // onReadyForLaunch() after abort must not clobber Aborted state or
        // emit readyForLaunch().
        auto task5 = LaunchTask::create(inst);
        auto ready_step = makeUniqueQObjectPtr<SyncAbortLaunchStep>(
            task5.get(), SyncAbortLaunchStep::AbortMode::RefuseReturnFalse);
        SyncAbortLaunchStep* ready_raw = ready_step.get();
        task5->appendStep(std::move(ready_step));
        QSignalSpy ready_spy(task5.get(), &LaunchTask::readyForLaunch);
        task5->start();
        QVERIFY(!task5->abort());
        ready_raw->emitReadyForLaunchSignal();
        QCOMPARE(ready_spy.count(), 0);
        task5.reset();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    void test_abortInControllerStartedOrLaunchTaskCreated()
    {
        // Aborting inside LaunchController::started() must prevent
        // executeTask() from resetting failureKind or starting refresh/launch.
        {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            auto inst = makeTestInstance(dir, u"1.20.4"_s);
            AccountList accounts;
            auto msa = makeMsaAccount(u"eeee"_s, u"Erin"_s, u"ErinGT"_s, true,
                                      AccountState::Unchecked);
            accounts.addAccount(msa);
            accounts.setDefaultAccount(msa);

            LaunchController controller;
            controller.setHeadless(true);
            controller.setInstance(inst);
            controller.setAccountList(&accounts);
            controller.setOnline(true);

            RefreshAbortObserver observer(&controller);
            QObject::connect(&controller, &Task::started, &observer,
                             &RefreshAbortObserver::onStarted);

            QSignalSpy aborted_spy(&controller, &Task::aborted);
            QSignalSpy failed_spy(&controller, &Task::failed);

            controller.start();

            QVERIFY(observer.m_triggered);
            QVERIFY(observer.m_abort_returned);
            QCOMPARE(aborted_spy.count(), 1);
            QCOMPARE(failed_spy.count(), 0);
            QCOMPARE(controller.failureKind(),
                     LaunchController::FailureKind::Launch);
            QVERIFY(!controller.isRunning());
            QVERIFY(!msa->isActive());
            QVERIFY(!inst->isRunning());
        }

        // Aborting inside LaunchController::launchTaskCreated() must abort
        // cleanly without starting the LaunchTask or leaving instance running.
        {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            auto inst = makeTestInstance(dir, u"1.20.4"_s);
            AccountList accounts;
            auto offline = MinecraftAccount::createOffline(u"OfflineGuy"_s);
            accounts.addAccount(offline);
            accounts.setDefaultAccount(offline);

            LaunchController controller;
            controller.setHeadless(true);
            controller.setInstance(inst);
            controller.setAccountList(&accounts);
            controller.setOnline(false);

            RefreshAbortObserver observer(&controller);
            QObject::connect(&controller, &LaunchController::launchTaskCreated,
                             &observer, &RefreshAbortObserver::onStarted);

            QSignalSpy aborted_spy(&controller, &Task::aborted);
            QSignalSpy failed_spy(&controller, &Task::failed);

            controller.start();

            QVERIFY(observer.m_triggered);
            QVERIFY(observer.m_abort_returned);
            QCOMPARE(aborted_spy.count(), 1);
            QCOMPARE(failed_spy.count(), 0);
            QCOMPARE(controller.failureKind(),
                     LaunchController::FailureKind::Launch);
            QVERIFY(!controller.isRunning());
            QVERIFY(!inst->isRunning());
            QVERIFY(controller.launchTask() != nullptr);
            QVERIFY(controller.launchTask()->wasAborted());
            QVERIFY(!controller.launchTask()->isRunning());
        }
    }

    void test_headlessAbortDuringAccountRefreshSetsLaunchFailure()
    {
        for (const AccountState state :
             {AccountState::Unchecked, AccountState::Offline})
        {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            auto inst = makeTestInstance(dir, u"1.20.4"_s);
            AccountList accounts;
            auto msa = makeMsaAccount(u"dddd"_s, u"Dana"_s, u"DanaGT"_s, true,
                                      state);
            accounts.addAccount(msa);
            accounts.setDefaultAccount(msa);

            // Pre-create the refresh task so we can abort the controller right
            // as refresh starts (before any network call runs).
            AccountTask* refresh_task = msa->refresh();
            QVERIFY(refresh_task != nullptr);
            QVERIFY(!refresh_task->isRunning());

            LaunchController controller;
            controller.setHeadless(true);
            controller.setInstance(inst);
            controller.setAccountList(&accounts);
            controller.setOnline(true);

            RefreshAbortObserver observer(&controller);
            QObject::connect(refresh_task, &Task::started, &observer,
                             &RefreshAbortObserver::onStarted);

            QSignalSpy aborted_spy(&controller, &Task::aborted);
            QSignalSpy failed_spy(&controller, &Task::failed);

            controller.start();

            QVERIFY(observer.m_triggered);
            QVERIFY(observer.m_abort_returned);
            QCOMPARE(aborted_spy.count(), 1);
            QCOMPARE(failed_spy.count(), 0);
            QCOMPARE(controller.failureKind(),
                     LaunchController::FailureKind::Launch);
            QVERIFY(!controller.isRunning());
            QVERIFY(!msa->isActive());
        }
    }
};

QTEST_GUILESS_MAIN(LaunchControllerTest)

#include "LaunchController_test.moc"
