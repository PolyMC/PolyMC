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

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUrl>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <system_error>
#include <utility>
#include <vector>

#ifndef Q_OS_WIN
#include <csignal>
#include <sys/resource.h>
#endif

#include <Application.h>
#include <minecraft/auth/AccountList.h>
#include <minecraft/auth/AccountTask.h>
#include <minecraft/auth/MSAOAuth.h>
#include <minecraft/auth/MinecraftAccount.h>
#include <minecraft/auth/Parsers.h>
#include <minecraft/services/ProfileServices.h>
#include <ui/MainWindow.h>
#include <ui/dialogs/LoginDialog.h>
#include <ui/dialogs/MSALoginDialog.h>
#include <ui/dialogs/SkinUploadDialog.h>
#include <ui/setupwizard/SetupWizard.h>

using namespace Qt::StringLiterals;

namespace
{

MinecraftAccountPtr makeFakeMsaAccount(const QString& profile_id,
                                       const QString& profile_name,
                                       const QString& gamertag,
                                       bool owns_minecraft)
{
    MinecraftAccountPtr account = MinecraftAccount::createBlankMSA();
    AccountData* data = account->accountData();
    data->msaClientID = u"00000000-0000-0000-0000-000000000000"_s;
    data->msaToken.token = u"fake-msa-access-token"_s;
    data->msaToken.refresh_token = u"fake-msa-refresh-token"_s;
    data->msaToken.validity = Validity::Assumed;
    data->yggdrasilToken.token = u"fake-ygg-access-token"_s;
    data->yggdrasilToken.validity = Validity::Assumed;
    if (!gamertag.isEmpty())
    {
        data->xboxApiToken.extra[u"gtg"_s] = gamertag;
    }
    if (!profile_id.isEmpty())
    {
        data->minecraftProfile.id = profile_id;
        data->minecraftProfile.name = profile_name;
        data->minecraftProfile.validity = Validity::Assumed;
    }
    data->minecraftEntitlement.ownsMinecraft = owns_minecraft;
    data->minecraftEntitlement.canPlayMinecraft = owns_minecraft;
    data->minecraftEntitlement.validity = Validity::Assumed;
    data->validity_ = Validity::Assumed;
    return account;
}

}  // namespace

class AccountTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void testValidateOfflineUsername()
    {
        QVERIFY(MinecraftAccount::validateOfflineUsername(u"ab"_s).hasValue());
        QVERIFY(
            MinecraftAccount::validateOfflineUsername(u"Steve_1234567890"_s)
                .hasValue());

        QVERIFY(!MinecraftAccount::validateOfflineUsername(u""_s).hasValue());
        QVERIFY(!MinecraftAccount::validateOfflineUsername(u"a"_s).hasValue());
        QVERIFY(
            !MinecraftAccount::validateOfflineUsername(u"12345678901234567"_s)
                 .hasValue());
        QVERIFY(
            !MinecraftAccount::validateOfflineUsername(u"bad name"_s)
                 .hasValue());
        QVERIFY(
            !MinecraftAccount::validateOfflineUsername(u"bad-name"_s)
                 .hasValue());
        QVERIFY(
            !MinecraftAccount::validateOfflineUsername(u"Steve\n"_s)
                 .hasValue());

        QVERIFY(
            MinecraftAccount::validateOfflineUsername(u"a"_s, true).hasValue());
        QVERIFY(MinecraftAccount::validateOfflineUsername(
                    u"very long name with spaces"_s, true)
                    .hasValue());
        QVERIFY(!MinecraftAccount::validateOfflineUsername(u""_s, true)
                     .hasValue());
        // With ignore_rules=true, GUI dialog allows any non-empty string
        // (control character rejection is enforced in the CLI only).
        QVERIFY(MinecraftAccount::validateOfflineUsername(u"a\tb"_s, true)
                    .hasValue());
    }

    void testBuildVerificationUrl()
    {
        const QUrl ms_link(u"https://www.microsoft.com/link"_s);
        QCOMPARE(MSAOAuth::buildVerificationUrl(ms_link, u"ABCD1234"_s).toString(),
                 u"https://www.microsoft.com/link?otc=ABCD1234"_s);

        const QUrl bare_link(u"https://MICROSOFT.COM/link"_s);
        QCOMPARE(
            MSAOAuth::buildVerificationUrl(bare_link, u"XYZ9"_s).toString(),
            u"https://microsoft.com/link?otc=XYZ9"_s);

        const QUrl existing_otc(u"https://www.microsoft.com/link?otc=KEEP"_s);
        QCOMPARE(
            MSAOAuth::buildVerificationUrl(existing_otc, u"NEW"_s).toString(),
            u"https://www.microsoft.com/link?otc=KEEP"_s);

        const QUrl other_path(u"https://www.microsoft.com/devicelogin"_s);
        QCOMPARE(
            MSAOAuth::buildVerificationUrl(other_path, u"ABCD"_s).toString(),
            u"https://www.microsoft.com/devicelogin"_s);

        const QUrl other_host(u"https://example.com/link"_s);
        QCOMPARE(
            MSAOAuth::buildVerificationUrl(other_host, u"ABCD"_s).toString(),
            u"https://example.com/link"_s);

        QCOMPARE(MSAOAuth::buildVerificationUrl(ms_link, QString()).toString(),
                 u"https://www.microsoft.com/link"_s);
    }

    void testParseAccountType()
    {
        const auto msa = AccountList::parseAccountType(u"msa"_s);
        QVERIFY(msa.hasValue());
        QCOMPARE(msa.value(), AccountType::MSA);

        const auto ms = AccountList::parseAccountType(u" Microsoft "_s);
        QVERIFY(ms.hasValue());
        QCOMPARE(ms.value(), AccountType::MSA);

        const auto offline = AccountList::parseAccountType(u"OFFLINE"_s);
        QVERIFY(offline.hasValue());
        QCOMPARE(offline.value(), AccountType::Offline);

        const auto authlib =
            AccountList::parseAccountType(u"authlib-injector"_s);
        QVERIFY(authlib.hasValue());
        QCOMPARE(authlib.value(), AccountType::AuthlibInjector);

        QVERIFY(!AccountList::parseAccountType(u"mojang"_s).hasValue());
        QVERIFY(!AccountList::parseAccountType(u""_s).hasValue());
    }

    void testAddOfflineAccountAndDrmCheck()
    {
        AccountList list;
        QVERIFY(!list.anyAccountIsValid());

        const auto no_game_msa = makeFakeMsaAccount(
            u"11111111111111111111111111111111"_s, u"NoGame"_s, u"NoGameTag"_s,
            false);
        list.addAccount(no_game_msa);
        QVERIFY(!list.anyAccountIsValid());

        const auto valid_msa = makeFakeMsaAccount(
            u"22222222222222222222222222222222"_s, u"Owner"_s, u"OwnerTag"_s,
            true);
        list.addAccount(valid_msa);
        QVERIFY(list.anyAccountIsValid());

        AccountList offline_list;
        QVERIFY(!offline_list.addOfflineAccount(u"a"_s).hasValue());

        if (offline_list.drmCheck())
        {
            const auto first = offline_list.addOfflineAccount(u"PlayerOne"_s);
            QVERIFY(first.hasValue());
            QCOMPARE(offline_list.count(), 1);
            QCOMPARE(offline_list.defaultAccount(), first.value());
            QCOMPARE(first.value()->profileName(), u"PlayerOne"_s);
            QCOMPARE(first.value()->accountState(), AccountState::Online);

            const auto second = offline_list.addOfflineAccount(u"PlayerTwo"_s);
            QVERIFY(second.hasValue());
            QCOMPARE(offline_list.count(), 2);
            QCOMPARE(offline_list.defaultAccount(), first.value());

            const auto relaxed =
                offline_list.addOfflineAccount(u"Custom Name!"_s, true);
            QVERIFY(relaxed.hasValue());
            QCOMPARE(offline_list.count(), 3);
            QCOMPARE(relaxed.value()->profileName(), u"Custom Name!"_s);
        }
        else
        {
            QVERIFY(!offline_list.addOfflineAccount(u"PlayerOne"_s).hasValue());
            offline_list.addAccount(valid_msa);
            QVERIFY(offline_list.drmCheck());
            const auto first = offline_list.addOfflineAccount(u"PlayerOne"_s);
            QVERIFY(first.hasValue());
            QCOMPARE(offline_list.count(), 2);
        }
    }

    void testResolveAccount()
    {
        AccountList list;
        const auto msa_steve = makeFakeMsaAccount(
            u"069a79f444e94726a5befca90e38aaf5"_s, u"Steve"_s, u"SteveGamer"_s,
            true);
        const auto offline_steve = MinecraftAccount::createOffline(u"Steve"_s);
        const auto offline_alex = MinecraftAccount::createOffline(u"Alex"_s);
        const auto offline_alex_lower =
            MinecraftAccount::createOffline(u"alex"_s);
        const auto profileless_msa = makeFakeMsaAccount(
            QString(), QString(), u"OnlyGamertag"_s, false);

        list.addAccount(msa_steve);
        list.addAccount(offline_steve);
        list.addAccount(offline_alex);
        list.addAccount(offline_alex_lower);
        list.addAccount(profileless_msa);

        // Empty selector
        const auto empty_res = list.resolveAccount(u"   "_s);
        QVERIFY(!empty_res.hasValue());
        QCOMPARE(empty_res.error().kind, AccountLookupError::InvalidSelector);

        // Not found
        const auto missing_res = list.resolveAccount(u"Nobody"_s);
        QVERIFY(!missing_res.hasValue());
        QCOMPARE(missing_res.error().kind, AccountLookupError::NotFound);

        // Profile ID (hyphenless)
        const auto by_id =
            list.resolveAccount(u"069a79f444e94726a5befca90e38aaf5"_s);
        QVERIFY(by_id.hasValue());
        QCOMPARE(by_id.value().account, msa_steve);
        QCOMPARE(by_id.value().row, 0);

        // Profile ID (hyphenated, uppercase)
        const auto by_uuid =
            list.resolveAccount(u"069A79F4-44E9-4726-A5BE-FCA90E38AAF5"_s);
        QVERIFY(by_uuid.hasValue());
        QCOMPARE(by_uuid.value().account, msa_steve);

        // Ambiguous name across types
        const auto ambiguous_steve = list.resolveAccount(u"Steve"_s);
        QVERIFY(!ambiguous_steve.hasValue());
        QCOMPARE(ambiguous_steve.error().kind, AccountLookupError::Ambiguous);

        // Disambiguated with type filter
        const auto filtered_offline =
            list.resolveAccount(u"Steve"_s, AccountType::Offline);
        QVERIFY(filtered_offline.hasValue());
        QCOMPARE(filtered_offline.value().account, offline_steve);

        const auto filtered_msa =
            list.resolveAccount(u"Steve"_s, AccountType::MSA);
        QVERIFY(filtered_msa.hasValue());
        QCOMPARE(filtered_msa.value().account, msa_steve);

        // Case-insensitive name collisions are ambiguous
        const auto ambiguous_exact_alex = list.resolveAccount(u"Alex"_s);
        QVERIFY(!ambiguous_exact_alex.hasValue());
        QCOMPARE(ambiguous_exact_alex.error().kind,
                 AccountLookupError::Ambiguous);

        const auto ambiguous_alex = list.resolveAccount(u"ALEX"_s);
        QVERIFY(!ambiguous_alex.hasValue());
        QCOMPARE(ambiguous_alex.error().kind, AccountLookupError::Ambiguous);

        // Profileless MSA lookup by gamertag (case-insensitive)
        const auto by_gamertag = list.resolveAccount(u"onlygamertag"_s);
        QVERIFY(by_gamertag.hasValue());
        QCOMPARE(by_gamertag.value().account, profileless_msa);

        // Player name "Bob" on one account vs gamertag "Bob" on another must
        // be ambiguous (must not silently pick player name over gamertag).
        const auto offline_bob = MinecraftAccount::createOffline(u"Bob"_s);
        const auto msa_bob_gt = makeFakeMsaAccount(
            u"33333333333333333333333333333333"_s, u"Robert"_s, u"Bob"_s, true);
        const auto msa_sam_both = makeFakeMsaAccount(
            u"44444444444444444444444444444444"_s, u"Sam"_s, u"Sam"_s, true);
        list.addAccount(offline_bob);
        list.addAccount(msa_bob_gt);
        list.addAccount(msa_sam_both);

        const auto ambiguous_bob = list.resolveAccount(u"Bob"_s);
        QVERIFY(!ambiguous_bob.hasValue());
        QCOMPARE(ambiguous_bob.error().kind, AccountLookupError::Ambiguous);

        // Single account whose player name and gamertag both match is added once
        const auto unique_sam = list.resolveAccount(u"Sam"_s);
        QVERIFY(unique_sam.hasValue());
        QCOMPARE(unique_sam.value().account, msa_sam_both);
    }

    void testRemoveAccountAt()
    {
        AccountList list;
        const auto a1 = MinecraftAccount::createOffline(u"FirstUser"_s);
        const auto a2 = MinecraftAccount::createOffline(u"SecondUser"_s);
        list.addAccount(a1);
        list.addAccount(a2);
        list.setDefaultAccount(a1);

        QVERIFY(!list.removeAccountAt(-1));
        QVERIFY(!list.removeAccountAt(2));

        QVERIFY(list.removeAccountAt(0));
        QCOMPARE(list.count(), 1);
        QVERIFY(list.defaultAccount() == nullptr);
        QCOMPARE(list.at(0), a2);

        QVERIFY(list.removeAccountAt(0));
        QCOMPARE(list.count(), 0);
    }

    void testParseSkinModel()
    {
        const auto classic = ProfileServiceAction::parseSkinModel(u"classic"_s);
        QVERIFY(classic.hasValue());
        QCOMPARE(classic.value(), ProfileServiceAction::SkinModel::Steve);
        QCOMPARE(ProfileServiceAction::skinModelName(classic.value()),
                 u"classic"_s);

        const auto steve = ProfileServiceAction::parseSkinModel(u" STEVE "_s);
        QVERIFY(steve.hasValue());
        QCOMPARE(steve.value(), ProfileServiceAction::SkinModel::Steve);

        const auto slim = ProfileServiceAction::parseSkinModel(u"slim"_s);
        QVERIFY(slim.hasValue());
        QCOMPARE(slim.value(), ProfileServiceAction::SkinModel::Alex);
        QCOMPARE(ProfileServiceAction::skinModelName(slim.value()), u"slim"_s);

        const auto alex = ProfileServiceAction::parseSkinModel(u"Alex"_s);
        QVERIFY(alex.hasValue());
        QCOMPARE(alex.value(), ProfileServiceAction::SkinModel::Alex);

        QVERIFY(!ProfileServiceAction::parseSkinModel(u"wide"_s).hasValue());
        QVERIFY(!ProfileServiceAction::parseSkinModel(u""_s).hasValue());
    }

    void testLoadSkinFile()
    {
        QTemporaryDir temp_dir;
        QVERIFY(temp_dir.isValid());

        // Valid PNG file
        const QString png_path = temp_dir.filePath(u"skin.png"_s);
        QImage skin(64, 64, QImage::Format_ARGB32);
        skin.fill(Qt::blue);
        QVERIFY(skin.save(png_path, "PNG"));

        const auto loaded = ProfileServiceAction::loadSkinFile(png_path);
        QVERIFY(loaded.hasValue());
        QVERIFY(!loaded.value().isEmpty());

        // Valid file:// URL
        const QString file_url = QUrl::fromLocalFile(png_path).toString();
        const auto loaded_url = ProfileServiceAction::loadSkinFile(file_url);
        QVERIFY(loaded_url.hasValue());
        QCOMPARE(loaded_url.value(), loaded.value());

        // Empty, missing, directory, remote URL, invalid URL
        QVERIFY(!ProfileServiceAction::loadSkinFile(u""_s).hasValue());
        QVERIFY(!ProfileServiceAction::loadSkinFile(
                     temp_dir.filePath(u"missing.png"_s))
                     .hasValue());
        QVERIFY(
            !ProfileServiceAction::loadSkinFile(temp_dir.path()).hasValue());
        QVERIFY(!ProfileServiceAction::loadSkinFile(
                     u"https://example.com/skin.png"_s)
                     .hasValue());
        QVERIFY(!ProfileServiceAction::loadSkinFile(u"file://"_s).hasValue());

        // Single-letter drive prefix like C:// must be treated as a local path,
        // not as a remote URL scheme.
        const auto drive_res =
            ProfileServiceAction::loadSkinFile(u"C://Users/me/skin.png"_s);
        QVERIFY(!drive_res.hasValue());
        QCOMPARE(drive_res.error().kind,
                 ProfileServiceAction::SkinLoadError::NotFound);
        QCOMPARE(drive_res.error().message, u"Skin file does not exist!"_s);

        // Relative path resolved against base_dir
        const auto rel_res =
            ProfileServiceAction::loadSkinFile(u"skin.png"_s, temp_dir.path());
        QVERIFY(rel_res.hasValue());
        QCOMPARE(rel_res.value(), loaded.value());

        // Non-PNG file
        const QString txt_path = temp_dir.filePath(u"not-a-skin.txt"_s);
        {
            QFile txt(txt_path);
            QVERIFY(txt.open(QIODevice::WriteOnly));
            txt.write("definitely not a png");
        }
        QVERIFY(!ProfileServiceAction::loadSkinFile(txt_path).hasValue());

        // Truncated PNG header only
        const QString bad_png_path = temp_dir.filePath(u"corrupt.png"_s);
        {
            QFile bad(bad_png_path);
            QVERIFY(bad.open(QIODevice::WriteOnly));
            bad.write("\x89PNG\r\n\x1a\ncorrupt");
        }
        QVERIFY(!ProfileServiceAction::loadSkinFile(bad_png_path).hasValue());
    }

    void testLoginDialogOfflineValidationOffscreen();
    void testMsaLoginDialogVerificationDisplayOffscreen();
    void testSkinUploadDialogValidationOffscreen();
    void testMsaDeviceCodeOfflineVsHttpError();
    void testAccountTaskFinishDestroysParentAccount();
    void testAuthDebugLogsNeverContainTokens();
    void testDamagedAccountListRecoveryAndBackupPermissions();
    void testHardenedAuthVerificationSkinCapAndRollback();
};

class OfflineLoginDialogDriver : public QObject
{
    Q_OBJECT

public:
    bool m_checked = false;
    bool m_passed = false;

public Q_SLOTS:
    void drive()
    {
        auto* dialog =
            qobject_cast<LoginDialog*>(QApplication::activeModalWidget());
        if (!dialog)
        {
            return;
        }
        m_checked = true;

        auto* user_edit = dialog->findChild<QLineEdit*>();
        auto* ignore_check = dialog->findChild<QCheckBox*>();
        auto* button_box = dialog->findChild<QDialogButtonBox*>();
        if (!user_edit || !ignore_check || !button_box)
        {
            dialog->reject();
            return;
        }
        QPushButton* ok_btn = button_box->button(QDialogButtonBox::Ok);
        if (!ok_btn)
        {
            dialog->reject();
            return;
        }

        bool ok = !ok_btn->isEnabled();

        // Single character rejected under default rules
        user_edit->clear();
        QTest::keyClicks(user_edit, u"a"_s);
        ok = ok && !ok_btn->isEnabled();

        // Invalid character rejected under default rules
        user_edit->clear();
        QTest::keyClicks(user_edit, u"bad name"_s);
        ok = ok && !ok_btn->isEnabled();

        // Valid name accepted under default rules
        user_edit->clear();
        QTest::keyClicks(user_edit, u"Steve_1"_s);
        ok = ok && ok_btn->isEnabled();

        // Relaxed rules allow spaces and short names, still reject empty
        ignore_check->setChecked(true);
        user_edit->clear();
        QTest::keyClicks(user_edit, u"Custom Name!"_s);
        ok = ok && ok_btn->isEnabled();

        user_edit->clear();
        Q_EMIT user_edit->textEdited(QString());
        ok = ok && !ok_btn->isEnabled();

        // Accept with valid offline username (runs offline task, no network)
        ignore_check->setChecked(false);
        user_edit->clear();
        QTest::keyClicks(user_edit, u"OffPlayer"_s);
        ok = ok && ok_btn->isEnabled();

        m_passed = ok;
        if (ok)
        {
            ok_btn->click();
        }
        else
        {
            dialog->reject();
        }
    }
};

class ModalMessageBoxCapture : public QObject
{
    Q_OBJECT

public:
    QString m_captured_text;

public Q_SLOTS:
    void captureAndClose()
    {
        auto* box =
            qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        if (!box)
        {
            return;
        }
        m_captured_text = box->text();
        box->accept();
    }
};

void AccountTest::testLoginDialogOfflineValidationOffscreen()
{
    OfflineLoginDialogDriver driver;
    QTimer::singleShot(0, &driver, &OfflineLoginDialogDriver::drive);

    const MinecraftAccountPtr account = LoginDialog::newAccount(
        nullptr, u"Enter offline username"_s, AccountType::Offline);

    QVERIFY(driver.m_checked);
    QVERIFY(driver.m_passed);
    QVERIFY(account != nullptr);
    QVERIFY(account->isOffline());
    QCOMPARE(account->profileName(), u"OffPlayer"_s);
}

void AccountTest::testMsaLoginDialogVerificationDisplayOffscreen()
{
    MSALoginDialog dialog;
    dialog.show();

    auto* label = dialog.findChild<QLabel*>(u"label"_s);
    auto* qr_label = dialog.findChild<QLabel*>(u"qrCodeLabel"_s);
    auto* action_button = dialog.findChild<QPushButton*>(u"actionButton"_s);
    QVERIFY(label != nullptr);
    QVERIFY(qr_label != nullptr);
    QVERIFY(action_button != nullptr);

    const QUrl uri(u"https://www.microsoft.com/link"_s);
    const QString code = u"TESTCODE"_s;
    QVERIFY(QMetaObject::invokeMethod(
        &dialog, "showVerificationUriAndCode", Qt::DirectConnection,
        Q_ARG(QUrl, uri), Q_ARG(QString, code), Q_ARG(int, 300)));

    const QString expected_url =
        u"https://www.microsoft.com/link?otc=TESTCODE"_s;
    QVERIFY(label->text().contains(expected_url));
    QVERIFY(label->text().contains(code));
    QVERIFY(qr_label->isVisible());
    QCOMPARE(qr_label->toolTip(), expected_url);
    QVERIFY(!qr_label->pixmap().isNull());
    QVERIFY(action_button->isVisible());

    QVERIFY(QMetaObject::invokeMethod(&dialog, "hideVerificationUriAndCode",
                                      Qt::DirectConnection));
    QVERIFY(!qr_label->isVisible());
    QVERIFY(!action_button->isVisible());
}

void AccountTest::testSkinUploadDialogValidationOffscreen()
{
    QTemporaryDir temp_dir;
    QVERIFY(temp_dir.isValid());

    const auto account = makeFakeMsaAccount(
        u"1234567890abcdef1234567890abcdef"_s, u"SkinTester"_s,
        u"SkinTag"_s, true);
    SkinUploadDialog dialog(account);
    dialog.show();

    auto* path_edit = dialog.findChild<QLineEdit*>(u"skinPathTextBox"_s);
    auto* cape_combo = dialog.findChild<QComboBox*>(u"capeCombo"_s);
    QVERIFY(path_edit != nullptr);
    QVERIFY(cape_combo != nullptr);
    QCOMPARE(cape_combo->count(), 1);

    // Non-existent file rejected before network
    path_edit->setText(temp_dir.filePath(u"does-not-exist.png"_s));
    {
        ModalMessageBoxCapture capture;
        QTimer::singleShot(0, &capture,
                           &ModalMessageBoxCapture::captureAndClose);
        dialog.onButtonBoxAccepted();
        QCOMPARE(capture.m_captured_text, u"Skin file does not exist!"_s);
        QCOMPARE(dialog.result(), QDialog::Rejected);
    }

    // Non-PNG file rejected before network
    const QString txt_path = temp_dir.filePath(u"bad.txt"_s);
    {
        QFile txt(txt_path);
        QVERIFY(txt.open(QIODevice::WriteOnly));
        txt.write("not a png");
    }
    path_edit->setText(txt_path);
    {
        ModalMessageBoxCapture capture;
        QTimer::singleShot(0, &capture,
                           &ModalMessageBoxCapture::captureAndClose);
        dialog.onButtonBoxAccepted();
        QCOMPARE(capture.m_captured_text,
                 u"Skin file is not a valid PNG image!"_s);
    }

    // Remote URL rejected before network
    path_edit->setText(u"https://example.com/skin.png"_s);
    {
        ModalMessageBoxCapture capture;
        QTimer::singleShot(0, &capture,
                           &ModalMessageBoxCapture::captureAndClose);
        dialog.onButtonBoxAccepted();
        QVERIFY(capture.m_captured_text.contains(u"remote URLs"_s));
    }
}

class FakeNetworkReply : public QNetworkReply
{
    Q_OBJECT

public:
    FakeNetworkReply(const QNetworkRequest& req,
                     QNetworkReply::NetworkError err, int http_status,
                     QByteArray body, QObject* parent = nullptr)
        : QNetworkReply(parent), m_body(std::move(body))
    {
        setRequest(req);
        setUrl(req.url());
        setOperation(QNetworkAccessManager::PostOperation);
        setOpenMode(QIODevice::ReadOnly);
        if (http_status > 0)
        {
            setAttribute(QNetworkRequest::HttpStatusCodeAttribute, http_status);
        }
        if (err != QNetworkReply::NoError)
        {
            setError(err, u"simulated network error"_s);
        }
        QTimer::singleShot(0, this, &FakeNetworkReply::finishNow);
    }

    void abort() override {}

protected:
    qint64 readData(char* data, qint64 max_size) override
    {
        const qint64 remaining = m_body.size() - m_offset;
        if (remaining <= 0)
        {
            return 0;
        }
        const qint64 count = qMin(remaining, max_size);
        std::memcpy(data, m_body.constData() + m_offset,
                    static_cast<size_t>(count));
        m_offset += count;
        return count;
    }

private Q_SLOTS:
    void finishNow()
    {
        setFinished(true);
        Q_EMIT finished();
    }

private:
    QByteArray m_body;
    qint64 m_offset = 0;
};

class FakeNetworkAccessManager : public QNetworkAccessManager
{
    Q_OBJECT

public:
    struct Response
    {
        QNetworkReply::NetworkError error = QNetworkReply::NoError;
        int http_status = 0;
        QByteArray body;
    };

    QNetworkReply::NetworkError m_error = QNetworkReply::NoError;
    int m_http_status = 0;
    QByteArray m_body;
    QList<Response> m_responses;

protected:
    QNetworkReply* createRequest(Operation /*op*/, const QNetworkRequest& req,
                                 QIODevice* /*outgoing_data*/) override
    {
        if (!m_responses.isEmpty())
        {
            const Response next = m_responses.takeFirst();
            return new FakeNetworkReply(req, next.error, next.http_status,
                                        next.body, this);
        }
        return new FakeNetworkReply(req, m_error, m_http_status, m_body, this);
    }
};

class MsaFinishedReceiver : public QObject
{
    Q_OBJECT

public:
    int m_count = 0;
    AccountTaskState m_state = AccountTaskState::STATE_CREATED;
    QString m_message;

public Q_SLOTS:
    void onFinished(AccountTaskState state, QString message)
    {
        ++m_count;
        m_state = state;
        m_message = std::move(message);
    }
};

void AccountTest::testMsaDeviceCodeOfflineVsHttpError()
{
    // No HTTP response (e.g. DNS failure / no internet) -> STATE_OFFLINE
    {
        FakeNetworkAccessManager nam;
        nam.m_error = QNetworkReply::HostNotFoundError;
        nam.m_http_status = 0;

        auto data = std::make_shared<AccountData>();
        MSAOAuth oauth(data, nullptr, &nam, u"test-client-id"_s);
        MsaFinishedReceiver receiver;
        connect(&oauth, &MSAOAuth::finished, &receiver,
                &MsaFinishedReceiver::onFinished);
        oauth.startLogin();

        QTRY_COMPARE(receiver.m_count, 1);
        QCOMPARE(receiver.m_state, AccountTaskState::STATE_OFFLINE);
        QCOMPARE(receiver.m_message, u"Microsoft user authentication failed."_s);
    }

    // HTTP 400 response -> STATE_FAILED_HARD
    {
        FakeNetworkAccessManager nam;
        nam.m_error = QNetworkReply::ProtocolInvalidOperationError;
        nam.m_http_status = 400;
        nam.m_body = "{\"error\":\"invalid_client\"}";

        auto data = std::make_shared<AccountData>();
        MSAOAuth oauth(data, nullptr, &nam, u"test-client-id"_s);
        MsaFinishedReceiver receiver;
        connect(&oauth, &MSAOAuth::finished, &receiver,
                &MsaFinishedReceiver::onFinished);
        oauth.startLogin();

        QTRY_COMPARE(receiver.m_count, 1);
        QCOMPARE(receiver.m_state, AccountTaskState::STATE_FAILED_HARD);
        QCOMPARE(receiver.m_message, u"Microsoft user authentication failed."_s);
    }
}

class AccountDropperOnFinish : public QObject
{
    Q_OBJECT

public:
    MinecraftAccountPtr m_account;
    int m_count = 0;

public Q_SLOTS:
    void onFinished()
    {
        ++m_count;
        m_account.reset();
    }
};

void AccountTest::testAccountTaskFinishDestroysParentAccount()
{
    MinecraftAccountPtr account = MinecraftAccount::createBlankMSA();
    account->accountData()->msaClientID = u"old-client-id"_s;
    account->accountData()->msaToken.refresh_token = u"dummy-refresh-token"_s;

    QPointer<AccountTask> task = account->refresh();
    QVERIFY(task != nullptr);

    AccountDropperOnFinish dropper;
    dropper.m_account = std::move(account);
    connect(task.data(), &Task::finished, &dropper,
            &AccountDropperOnFinish::onFinished);

    task->start();
    QCOMPARE(dropper.m_count, 1);
    QVERIFY(task.isNull());
}

namespace
{

QStringList* g_captured_auth_logs = nullptr;
QtMessageHandler g_previous_msg_handler = nullptr;

void captureAuthLogHandler(QtMsgType type, const QMessageLogContext& ctx,
                           const QString& msg)
{
    if (g_captured_auth_logs)
    {
        g_captured_auth_logs->append(msg);
    }
    if (g_previous_msg_handler)
    {
        g_previous_msg_handler(type, ctx, msg);
    }
}

struct ScopedLogCapture
{
    QStringList m_messages;

    ScopedLogCapture()
    {
        g_captured_auth_logs = &m_messages;
        g_previous_msg_handler = qInstallMessageHandler(captureAuthLogHandler);
    }

    ~ScopedLogCapture()
    {
        qInstallMessageHandler(g_previous_msg_handler);
        g_previous_msg_handler = nullptr;
        g_captured_auth_logs = nullptr;
    }
};

}  // namespace

void AccountTest::testAuthDebugLogsNeverContainTokens()
{
    ScopedLogCapture capture;

    const QByteArray xtoken_json =
        "{\"IssueInstant\":\"2026-01-01T00:00:00Z\","
        "\"NotAfter\":\"2026-01-02T00:00:00Z\","
        "\"Token\":\"SECRET_XBOX_TOKEN_VALUE\","
        "\"DisplayClaims\":{\"xui\":[{\"uhs\":\"12345\"}]}}";
    const auto xtoken = Parsers::parseXTokenResponse(xtoken_json, u"Xbox"_s);
    QVERIFY(xtoken.hasValue());

    const QByteArray mojang_json =
        "{\"username\":\"user\",\"expires_in\":86400,"
        "\"access_token\":\"SECRET_MOJANG_JWT_VALUE\"}";
    const auto mojang_token = Parsers::parseMojangResponse(mojang_json);
    QVERIFY(mojang_token.hasValue());

    FakeNetworkAccessManager nam;
    nam.m_error = QNetworkReply::HostNotFoundError;
    auto data = std::make_shared<AccountData>();
    data->msaClientID = u"test-client-id"_s;
    data->msaToken.refresh_token = u"SECRET_REFRESH_END9876"_s;
    MSAOAuth oauth(data, nullptr, &nam, u"test-client-id"_s);
    MsaFinishedReceiver receiver;
    connect(&oauth, &MSAOAuth::finished, &receiver,
            &MsaFinishedReceiver::onFinished);
    oauth.startRefresh();
    QTRY_COMPARE(receiver.m_count, 1);

    const QString joined = capture.m_messages.join(u'\n');
    QVERIFY(!joined.contains(u"SECRET_XBOX_TOKEN_VALUE"_s));
    QVERIFY(!joined.contains(u"SECRET_MOJANG_JWT_VALUE"_s));
    QVERIFY(!joined.contains(u"SECRET_REFRESH_END9876"_s));
    QVERIFY(!joined.contains(u"END9876"_s));
}

void AccountTest::testDamagedAccountListRecoveryAndBackupPermissions()
{
    struct DamagedCase
    {
        const char* name;
        QByteArray content;
        bool has_surviving_msa;
        QFileDevice::Permissions initial_perms;
    };

    const QList<DamagedCase> cases = {
        {"empty", QByteArray(), false,
         QFile::ReadOwner | QFile::WriteOwner},
        {"empty_obj", QByteArray("{}\n"), false,
         QFile::ReadOwner | QFile::WriteOwner},
        {"format_v2", QByteArray("{\"formatVersion\":2,\"accounts\":[]}\n"),
         false,
         QFile::ReadOwner | QFile::WriteOwner | QFile::ReadGroup |
             QFile::ReadOther},
        {"v3_legacy_mojang",
         QByteArray("{\"formatVersion\":3,\"accounts\":["
                    "{\"active\":true,\"type\":\"MSA\","
                    "\"profile\":{\"capes\":[],"
                    "\"id\":\"069a79f444e94726a5befca90e38aaf5\","
                    "\"name\":\"KeepMe\","
                    "\"skin\":{\"id\":\"\",\"url\":\"\",\"variant\":\"CLASSIC\"}}},"
                    "{\"type\":\"Mojang\",\"username\":\"old@example.com\"}"
                    "]}\n"),
         true, QFile::ReadOwner | QFile::WriteOwner},
    };

    for (const DamagedCase& c : cases)
    {
        QTemporaryDir temp_dir;
        QVERIFY(temp_dir.isValid());
        const QString path = temp_dir.filePath(u"accounts.json"_s);
        const QString backup_path =
            temp_dir.filePath(u"accounts-damaged.json"_s);

        {
            QFile f(path);
            QVERIFY2(f.open(QIODevice::WriteOnly), c.name);
            QCOMPARE(f.write(c.content), c.content.size());
        }
#ifndef Q_OS_WIN
        QVERIFY2(QFile::setPermissions(path, c.initial_perms), c.name);
#endif

        // Read-only list must never rename or modify the damaged file.
        {
            AccountList ro;
            ro.setReadOnly(true);
            ro.setListFilePath(path, false);
            QVERIFY2(!ro.loadList(), c.name);
            QVERIFY2(ro.hasLoadError(), c.name);
            QVERIFY2(!ro.saveList(), c.name);
            QVERIFY2(!QFileInfo::exists(backup_path), c.name);
            QFile check(path);
            QVERIFY(check.open(QIODevice::ReadOnly));
            QCOMPARE(check.readAll(), c.content);
        }

        // GUI-style list with autosave renames damaged file to a free backup
        // name, saves the new account, and survives a reload.
        bool seeded_strict_owner = false;
        {
            AccountList gui_list;
            gui_list.setListFilePath(path, true);
            QVERIFY2(!gui_list.loadList(), c.name);
            QVERIFY2(gui_list.hasLoadError(), c.name);

            if (!gui_list.drmCheck())
            {
                seeded_strict_owner = true;
                gui_list.addAccount(makeFakeMsaAccount(
                    u"33333333333333333333333333333333"_s, u"StrictOwner"_s,
                    u"StrictTag"_s, true));
                QVERIFY2(gui_list.lastSaveSucceeded(), c.name);
            }

            const auto added =
                gui_list.addOfflineAccount(u"NewGuiUser"_s, false);
            QVERIFY2(added.hasValue(), c.name);
            QVERIFY2(gui_list.lastSaveSucceeded(), c.name);
            QVERIFY2(gui_list.hasLoadError(), c.name);
            // A second save in the same session must not create another backup.
            QVERIFY2(gui_list.saveList(), c.name);
            QVERIFY2(
                !QFileInfo::exists(
                    temp_dir.filePath(u"accounts-damaged-1.json"_s)),
                c.name);
        }

        // Backup exists, matches original bytes, and is no more readable to
        // group/other users than the original.
        {
            QFile backup(backup_path);
            QVERIFY2(backup.exists(), c.name);
            QVERIFY2(backup.open(QIODevice::ReadOnly), c.name);
            QCOMPARE(backup.readAll(), c.content);
#ifndef Q_OS_WIN
            const QFileDevice::Permissions backup_perms =
                QFileInfo(backup_path).permissions();
            const QFileDevice::Permissions group_other =
                QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup |
                QFile::ReadOther | QFile::WriteOther | QFile::ExeOther;
            QCOMPARE(backup_perms & group_other, QFileDevice::Permissions());
#endif
        }

        // Fresh reload succeeds and keeps the new account (plus surviving MSA).
        {
            AccountList reloaded;
            reloaded.setListFilePath(path, false);
            QVERIFY2(reloaded.loadList(), c.name);
            QVERIFY2(!reloaded.hasLoadError(), c.name);
            const int expected_count =
                1 + (c.has_surviving_msa ? 1 : 0) +
                (seeded_strict_owner ? 1 : 0);
            QCOMPARE(reloaded.count(), expected_count);
            QVERIFY2(reloaded.resolveAccount(u"NewGuiUser"_s).hasValue(),
                     c.name);
            if (c.has_surviving_msa)
            {
                QVERIFY2(reloaded.resolveAccount(u"KeepMe"_s).hasValue(),
                         c.name);
            }
        }
    }

    // Never overwrite or delete an existing accounts-damaged.json backup.
    {
        QTemporaryDir temp_dir;
        QVERIFY(temp_dir.isValid());
        const QString path = temp_dir.filePath(u"accounts.json"_s);
        const QString first_backup =
            temp_dir.filePath(u"accounts-damaged.json"_s);
        const QString second_backup =
            temp_dir.filePath(u"accounts-damaged-1.json"_s);
        const QByteArray earlier_bytes = "EARLIER_BACKUP_CONTENT\n";
        const QByteArray damaged_bytes = "{}\n";

        {
            QFile f(first_backup);
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write(earlier_bytes), earlier_bytes.size());
        }
        {
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write(damaged_bytes), damaged_bytes.size());
        }

        AccountList gui_list;
        gui_list.setListFilePath(path, true);
        QVERIFY(!gui_list.loadList());
        QVERIFY(gui_list.hasLoadError());
        if (!gui_list.drmCheck())
        {
            gui_list.addAccount(makeFakeMsaAccount(
                u"44444444444444444444444444444444"_s, u"StrictOwner2"_s,
                u"StrictTag2"_s, true));
            QVERIFY(gui_list.lastSaveSucceeded());
        }
        QVERIFY(gui_list.addOfflineAccount(u"SecondUser"_s, false)
                    .hasValue());
        QVERIFY(gui_list.lastSaveSucceeded());

        QFile check_first(first_backup);
        QVERIFY(check_first.open(QIODevice::ReadOnly));
        QCOMPARE(check_first.readAll(), earlier_bytes);

        QFile check_second(second_backup);
        QVERIFY(check_second.open(QIODevice::ReadOnly));
        QCOMPARE(check_second.readAll(), damaged_bytes);
    }

#ifndef Q_OS_WIN
    // If writing the new file fails after renaming the damaged file, restore
    // the damaged file back to accounts.json and retry on the next save.
    {
        QTemporaryDir temp_dir;
        QVERIFY(temp_dir.isValid());
        const QString path = temp_dir.filePath(u"accounts.json"_s);
        const QString backup_path =
            temp_dir.filePath(u"accounts-damaged.json"_s);
        const QByteArray damaged_bytes =
            "{\"formatVersion\":3,\"accounts\":["
            "{\"active\":true,\"type\":\"Offline\","
            "\"profile\":{\"capes\":[],"
            "\"id\":\"5627dd98e6be3c21b8a8e92344183641\","
            "\"name\":\"OfflineKeep\","
            "\"skin\":{\"id\":\"\",\"url\":\"\",\"variant\":\"CLASSIC\"}},"
            "\"ygg\":{\"iat\":0,\"token\":\"offline\"}},"
            "{\"type\":\"Mojang\",\"username\":\"old@example.com\"}"
            "]}\n";
        {
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write(damaged_bytes), damaged_bytes.size());
        }

        AccountList gui_list;
        gui_list.setListFilePath(path, false);
        QVERIFY(!gui_list.loadList());
        QVERIFY(gui_list.hasLoadError());

        struct FsizeGuard
        {
            struct rlimit m_old_limit{};
            void (*m_old_sigxfsz)(int) = SIG_DFL;
            QtMessageHandler m_old_handler = nullptr;
            bool m_active = false;

            static void discardLogs(QtMsgType, const QMessageLogContext&,
                                    const QString&)
            {
            }

            bool activate()
            {
                if (::getrlimit(RLIMIT_FSIZE, &m_old_limit) != 0)
                {
                    return false;
                }
                m_old_handler = qInstallMessageHandler(&discardLogs);
                m_old_sigxfsz = std::signal(SIGXFSZ, SIG_IGN);
                struct rlimit tiny = m_old_limit;
                tiny.rlim_cur = 1;
                if (::setrlimit(RLIMIT_FSIZE, &tiny) != 0)
                {
                    std::signal(SIGXFSZ, m_old_sigxfsz);
                    qInstallMessageHandler(m_old_handler);
                    return false;
                }
                m_active = true;
                return true;
            }

            void restore()
            {
                if (!m_active)
                {
                    return;
                }
                m_active = false;
                ::setrlimit(RLIMIT_FSIZE, &m_old_limit);
                std::signal(SIGXFSZ, m_old_sigxfsz);
                qInstallMessageHandler(m_old_handler);
            }

            ~FsizeGuard() { restore(); }
        };

        bool first_save_ok = true;
        {
            FsizeGuard guard;
            QVERIFY(guard.activate());
            first_save_ok = gui_list.saveList();
            guard.restore();
        }
        QVERIFY(!first_save_ok);
        QVERIFY(!gui_list.lastSaveSucceeded());
        QVERIFY(QFileInfo::exists(path));
        QVERIFY(!QFileInfo::exists(backup_path));
        {
            QFile check_restored(path);
            QVERIFY(check_restored.open(QIODevice::ReadOnly));
            QCOMPARE(check_restored.readAll(), damaged_bytes);
        }

        // Next save once writes work again must still back up and succeed.
        QVERIFY(gui_list.saveList());
        QVERIFY(gui_list.lastSaveSucceeded());
        {
            QFile check_backup(backup_path);
            QVERIFY(check_backup.exists());
            QVERIFY(check_backup.open(QIODevice::ReadOnly));
            QCOMPARE(check_backup.readAll(), damaged_bytes);
        }
        AccountList reloaded;
        reloaded.setListFilePath(path, false);
        QVERIFY(reloaded.loadList());
        QVERIFY(!reloaded.hasLoadError());
        QVERIFY(reloaded.resolveAccount(u"OfflineKeep"_s).hasValue());
    }
#endif
}

void AccountTest::testHardenedAuthVerificationSkinCapAndRollback()
{
    // 1. Non-HTTPS, custom port, or userinfo link URLs must not get otc
    //    appended; canonical https://www.microsoft.com/link gets ?otc=.
    const QUrl http_url(u"http://www.microsoft.com/link"_s);
    QCOMPARE(MSAOAuth::buildVerificationUrl(http_url, u"ABCD1234"_s),
             http_url);
    const QUrl port_url(u"https://www.microsoft.com:8443/link"_s);
    QCOMPARE(MSAOAuth::buildVerificationUrl(port_url, u"ABCD1234"_s),
             port_url);
    const QUrl userinfo_url(u"https://user@www.microsoft.com/link"_s);
    QCOMPARE(MSAOAuth::buildVerificationUrl(userinfo_url, u"ABCD1234"_s),
             userinfo_url);
    const QUrl https_url(u"https://www.microsoft.com/link"_s);
    QCOMPARE(
        MSAOAuth::buildVerificationUrl(https_url, u"ABCD1234"_s).toString(),
        u"https://www.microsoft.com/link?otc=ABCD1234"_s);

    // 2. Non-HTTPS device-code verification_uri rejected -> STATE_FAILED_HARD.
    {
        FakeNetworkAccessManager nam;
        nam.m_error = QNetworkReply::NoError;
        nam.m_http_status = 200;
        nam.m_body =
            "{\"device_code\":\"dc1\",\"user_code\":\"UC1\","
            "\"verification_uri\":\"file:///etc/passwd\","
            "\"expires_in\":60,\"interval\":1}";
        auto data = std::make_shared<AccountData>();
        MSAOAuth oauth(data, nullptr, &nam, u"test-client-id"_s);
        MsaFinishedReceiver receiver;
        connect(&oauth, &MSAOAuth::finished, &receiver,
                &MsaFinishedReceiver::onFinished);
        oauth.startLogin();
        QTRY_COMPARE(receiver.m_count, 1);
        QCOMPARE(receiver.m_state, AccountTaskState::STATE_FAILED_HARD);
    }

    // 3. Poll pre-HTTP network drop and HTTP 503 both classify as STATE_OFFLINE.
    for (const FakeNetworkAccessManager::Response& poll_err :
         QList<FakeNetworkAccessManager::Response>{
             {QNetworkReply::HostNotFoundError, 0, {}},
             {QNetworkReply::ServiceUnavailableError, 503, {}},
         })
    {
        FakeNetworkAccessManager nam;
        nam.m_responses = {
            {QNetworkReply::NoError, 200,
             "{\"device_code\":\"dc2\",\"user_code\":\"UC2\","
             "\"verification_uri\":\"https://www.microsoft.com/link\","
             "\"expires_in\":60,\"interval\":1}"},
            poll_err,
        };
        auto data = std::make_shared<AccountData>();
        MSAOAuth oauth(data, nullptr, &nam, u"test-client-id"_s);
        QSignalSpy show_spy(&oauth, &MSAOAuth::showVerificationUriAndCode);
        MsaFinishedReceiver receiver;
        connect(&oauth, &MSAOAuth::finished, &receiver,
                &MsaFinishedReceiver::onFinished);
        oauth.startLogin();
        QTRY_COMPARE(show_spy.count(), 1);
        QVERIFY(QMetaObject::invokeMethod(&oauth, "onPollTimeout"));
        QTRY_COMPARE(receiver.m_count, 1);
        QCOMPARE(receiver.m_state, AccountTaskState::STATE_OFFLINE);
    }

    // 4. Oversized file (>256 KiB) and oversized PNG dimensions (>1024x1024)
    //    rejected before full pixel decode.
    {
        QTemporaryDir temp_dir;
        QVERIFY(temp_dir.isValid());
        const QString huge_path = temp_dir.filePath(u"huge.png"_s);
        QFile huge(huge_path);
        QVERIFY(huge.open(QIODevice::WriteOnly));
        QVERIFY(huge.resize(300 * 1024));
        huge.close();

        const auto res = ProfileServiceAction::loadSkinFile(huge_path);
        QVERIFY(!res.hasValue());
        QCOMPARE(res.error().kind,
                 ProfileServiceAction::SkinLoadError::InvalidInput);

        QImage big_img(1200, 1200, QImage::Format_Mono);
        big_img.fill(0);
        const QString bomb_path = temp_dir.filePath(u"bomb.png"_s);
        QVERIFY(big_img.save(bomb_path, "PNG"));
        QVERIFY(QFileInfo(bomb_path).size() < 256 * 1024);

        const auto bomb_res = ProfileServiceAction::loadSkinFile(bomb_path);
        QVERIFY(!bomb_res.hasValue());
        QCOMPARE(bomb_res.error().kind,
                 ProfileServiceAction::SkinLoadError::InvalidInput);
    }

    // 5. addOfflineAccount rolls back cleanly on save failure for BOTH new
    //    inserts and duplicate-username replacement of an existing default
    //    offline account; no-op setDefaultAccount resets m_last_save_ok.
    {
        QTemporaryDir temp_dir;
        QVERIFY(temp_dir.isValid());
        const QString parent_blocker = temp_dir.filePath(u"not-a-dir"_s);
        {
            QFile blocker(parent_blocker);
            QVERIFY(blocker.open(QIODevice::WriteOnly));
            QCOMPARE(blocker.write("x"), 1);
        }
        const QString blocked_path = parent_blocker + u"/accounts.json"_s;

        AccountList list;
        list.setListFilePath(blocked_path, false);
        if (!list.drmCheck())
        {
            list.addAccount(makeFakeMsaAccount(
                u"66666666666666666666666666666666"_s, u"RollbackOwner"_s,
                u"Tag"_s, true));
        }
        const auto existing_offline =
            MinecraftAccount::createOffline(u"ExistingOff"_s);
        list.addAccount(existing_offline);
        list.setDefaultAccount(existing_offline);
        list.setListFilePath(blocked_path, true);

        const int before_count = list.count();
        // 5a: new offline account fails save -> removed, default preserved.
        const auto new_res = list.addOfflineAccount(u"ShouldRollback"_s, false);
        QVERIFY(!new_res.hasValue());
        QCOMPARE(new_res.error().kind, AccountAddError::SaveFailed);
        QCOMPARE(list.count(), before_count);
        QCOMPARE(list.defaultAccount(), existing_offline);
        QVERIFY(!list.lastSaveSucceeded());

        // 5b: duplicate offline username fails save -> existing account
        //     restored in list and stays default (not deleted or dangling).
        const auto dup_res = list.addOfflineAccount(u"ExistingOff"_s, false);
        QVERIFY(!dup_res.hasValue());
        QCOMPARE(dup_res.error().kind, AccountAddError::SaveFailed);
        QCOMPARE(list.count(), before_count);
        QCOMPARE(list.defaultAccount(), existing_offline);
        QVERIFY(list.resolveAccount(u"ExistingOff"_s).hasValue());
        QCOMPARE(list.resolveAccount(u"ExistingOff"_s).value().account,
                 existing_offline);
        QVERIFY(!list.lastSaveSucceeded());

        // 5c: no-op setDefaultAccount resets m_last_save_ok to true.
        list.setDefaultAccount(existing_offline);
        QVERIFY(list.lastSaveSucceeded());
    }

    // 6. Broken symlink at accounts.json must set loadError (not be treated as
    //    a fresh missing file).
    {
        QTemporaryDir temp_dir;
        QVERIFY(temp_dir.isValid());
        const QString link_path = temp_dir.filePath(u"accounts.json"_s);
        const QString missing_target = temp_dir.filePath(u"does-not-exist"_s);
        std::error_code ec;
        std::filesystem::create_symlink(missing_target.toStdU16String(),
                                        link_path.toStdU16String(), ec);
        if (!ec)
        {
            AccountList broken_list;
            broken_list.setListFilePath(link_path, false);
            QVERIFY(!broken_list.loadList());
            QVERIFY(broken_list.hasLoadError());
        }
    }
}

namespace
{

bool verifyWarningBox(MainWindow* mw, const QString& load_err)
{
    const QList<QMessageBox*> boxes = mw->findChildren<QMessageBox*>();
    if (boxes.size() != 1)
    {
        const long long count = boxes.size();
        std::fprintf(stderr,
                     "FAIL: expected 1 warning QMessageBox, got %lld\n", count);
        return false;
    }
    const QString text = boxes.first()->text();
    const bool has_err = text.contains(load_err);
    const bool has_backup_note =
        text.contains(u"accounts-damaged.json"_s, Qt::CaseInsensitive);
    boxes.first()->accept();
    QCoreApplication::processEvents();
    if (!has_err || !has_backup_note)
    {
        std::fprintf(stderr, "FAIL: warning text missing expected info: %s\n",
                     qPrintable(text));
        return false;
    }
    return true;
}

bool testMainWindowAccountLoadWarningOffscreen()
{

    const QByteArray offline_and_mojang =
        "{\"formatVersion\":3,\"accounts\":["
        "{\"active\":true,\"type\":\"Offline\","
        "\"profile\":{\"capes\":[],"
        "\"id\":\"5627dd98e6be3c21b8a8e92344183641\","
        "\"name\":\"OfflineDef\","
        "\"skin\":{\"id\":\"\",\"url\":\"\",\"variant\":\"CLASSIC\"}},"
        "\"ygg\":{\"iat\":0,\"token\":\"offline\"}},"
        "{\"type\":\"Mojang\",\"username\":\"old@example.com\"}"
        "]}\n";

    // Case 1: Offline default account refreshes and saves after MainWindow's
    // first paint; warning and backup must both appear without duplicate
    // backups on later saves.
    {
        QTemporaryDir temp_dir(QDir::currentPath() + u"/account-mw-XXXXXX"_s);
        if (!temp_dir.isValid())
        {
            return false;
        }
        {
            QFile cfg(temp_dir.filePath(u"polymc.cfg"_s));
            if (!cfg.open(QIODevice::WriteOnly))
            {
                return false;
            }
            cfg.write("[General]\n"
                      "Language=en\n"
                      "FlameKeyShouldBeFetchedOnStartup=false\n"
                      "CheckUpdate=false\n");
        }
        const QString accounts_path = temp_dir.filePath(u"accounts.json"_s);
        {
            QFile f(accounts_path);
            if (!f.open(QIODevice::WriteOnly))
            {
                return false;
            }
            f.write(offline_and_mojang);
        }

        const QString saved_cwd = QDir::currentPath();
        QList<QByteArray> storage = {
            QByteArray("polymc"),
            QByteArray("-d"),
            temp_dir.path().toLocal8Bit(),
        };
        std::vector<char*> argv_ptrs = {storage[0].data(), storage[1].data(),
                                        storage[2].data(), nullptr};
        int argc = static_cast<int>(argv_ptrs.size() - 1);

        bool ok = false;
        {
            Application app(argc, argv_ptrs.data());
            QMetaObject::invokeMethod(&app, &Application::start,
                                      Qt::QueuedConnection);
            QCoreApplication::processEvents();
            QCoreApplication::processEvents();

            MainWindow* mw = nullptr;
            for (QWidget* w : QApplication::topLevelWidgets())
            {
                if (auto* candidate = qobject_cast<MainWindow*>(w))
                {
                    mw = candidate;
                    break;
                }
            }
            const QString backup_path =
                temp_dir.filePath(u"accounts-damaged.json"_s);
            if (mw && !QFileInfo::exists(backup_path))
            {
                mw->repaint();
                QCoreApplication::processEvents();
            }
            if (!mw || !app.accounts() || !app.accounts()->hasLoadError() ||
                !QFileInfo::exists(backup_path))
            {
                std::fprintf(stderr,
                             "FAIL: MainWindow, load error, or early backup "
                             "missing (mw=%d err=%d backup=%d)\n",
                             mw != nullptr ? 1 : 0,
                             (app.accounts() && app.accounts()->hasLoadError())
                                 ? 1
                                 : 0,
                             QFileInfo::exists(backup_path) ? 1 : 0);
            }
            else if (verifyWarningBox(mw, app.accounts()->loadError()))
            {
                if (!app.accounts()->drmCheck())
                {
                    app.accounts()->addAccount(makeFakeMsaAccount(
                        u"55555555555555555555555555555555"_s, u"GuiOwner"_s,
                        u"GuiTag"_s, true));
                }
                const auto added =
                    app.accounts()->addOfflineAccount(u"GuiSaved"_s, false);
                ok = added.hasValue() && app.accounts()->lastSaveSucceeded() &&
                     app.accounts()->hasLoadError() &&
                     !QFileInfo::exists(
                         temp_dir.filePath(u"accounts-damaged-1.json"_s));
            }
        }
        QDir::setCurrent(saved_cwd);
        if (!ok)
        {
            return false;
        }
        QFile backup(temp_dir.filePath(u"accounts-damaged.json"_s));
        AccountList reloaded;
        reloaded.setListFilePath(accounts_path, false);
        if (!backup.open(QIODevice::ReadOnly) ||
            backup.readAll() != offline_and_mojang || !reloaded.loadList() ||
            !reloaded.resolveAccount(u"OfflineDef"_s).hasValue() ||
            !reloaded.resolveAccount(u"GuiSaved"_s).hasValue())
        {
            std::fprintf(stderr, "FAIL: backup or reload verification failed\n");
            return false;
        }
    }

    // Case 2: Save completes while SetupWizard is open before MainWindow opens.
    {
        QTemporaryDir temp_dir(QDir::currentPath() + u"/account-wiz-XXXXXX"_s);
        if (!temp_dir.isValid())
        {
            return false;
        }
        {
            QFile cfg(temp_dir.filePath(u"polymc.cfg"_s));
            if (!cfg.open(QIODevice::WriteOnly))
            {
                return false;
            }
            cfg.write("[General]\n"
                      "FlameKeyShouldBeFetchedOnStartup=false\n"
                      "CheckUpdate=false\n");
        }
        const QString accounts_path = temp_dir.filePath(u"accounts.json"_s);
        {
            QFile f(accounts_path);
            if (!f.open(QIODevice::WriteOnly))
            {
                return false;
            }
            f.write("{\"formatVersion\":2,\"accounts\":[]}\n");
        }

        const QString saved_cwd = QDir::currentPath();
        QList<QByteArray> storage = {
            QByteArray("polymc"),
            QByteArray("-d"),
            temp_dir.path().toLocal8Bit(),
        };
        std::vector<char*> argv_ptrs = {storage[0].data(), storage[1].data(),
                                        storage[2].data(), nullptr};
        int argc = static_cast<int>(argv_ptrs.size() - 1);

        bool ok = false;
        {
            Application app(argc, argv_ptrs.data());
            QMetaObject::invokeMethod(&app, &Application::start,
                                      Qt::QueuedConnection);
            QCoreApplication::processEvents();

            SetupWizard* wizard = nullptr;
            for (QWidget* w : QApplication::topLevelWidgets())
            {
                if (auto* candidate = qobject_cast<SetupWizard*>(w))
                {
                    wizard = candidate;
                    break;
                }
            }
            if (!wizard || !app.accounts() || !app.accounts()->hasLoadError())
            {
                std::fprintf(stderr,
                             "FAIL: SetupWizard or load error missing\n");
            }
            else if (!app.accounts()->saveList())
            {
                std::fprintf(stderr,
                             "FAIL: save during SetupWizard failed\n");
            }
            else
            {
                wizard->accept();
                QCoreApplication::processEvents();

                MainWindow* mw = nullptr;
                for (QWidget* w : QApplication::topLevelWidgets())
                {
                    if (auto* candidate = qobject_cast<MainWindow*>(w))
                    {
                        mw = candidate;
                        break;
                    }
                }
                ok = mw && verifyWarningBox(mw, app.accounts()->loadError());
            }
        }
        QDir::setCurrent(saved_cwd);
        if (!ok)
        {
            return false;
        }
    }

    return true;
}

}  // namespace

int main(int argc, char* argv[])
{
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
    {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }
    int rc = 0;
    {
        QApplication app(argc, argv);
        AccountTest tc;
        rc = QTest::qExec(&tc, argc, argv);
    }
    if (rc != 0)
    {
        return rc;
    }
    if (!testMainWindowAccountLoadWarningOffscreen())
    {
        return 1;
    }
    return 0;
}

#include "Account_test.moc"
