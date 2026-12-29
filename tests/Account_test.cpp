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
#include <QPushButton>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUrl>

#include <cstring>

#include <minecraft/auth/AccountList.h>
#include <minecraft/auth/MSAOAuth.h>
#include <minecraft/auth/MinecraftAccount.h>
#include <minecraft/auth/Parsers.h>
#include <minecraft/services/ProfileServices.h>
#include <ui/dialogs/LoginDialog.h>
#include <ui/dialogs/MSALoginDialog.h>
#include <ui/dialogs/SkinUploadDialog.h>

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

    void testSaveLoadAndFilePermissions()
    {
        QTemporaryDir temp_dir;
        QVERIFY(temp_dir.isValid());
        const QString path = temp_dir.filePath(u"accounts.json"_s);

        AccountList writer;
        writer.setListFilePath(path, true);
        const auto msa = makeFakeMsaAccount(
            u"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"_s, u"TestMsa"_s, u"TestTag"_s,
            true);
        const auto offline = MinecraftAccount::createOffline(u"TestOff"_s);
        writer.addAccount(msa);
        writer.addAccount(offline);
        writer.setDefaultAccount(msa);
        QVERIFY(writer.lastSaveSucceeded());

#ifndef Q_OS_WIN
        const QFileDevice::Permissions perms = QFileInfo(path).permissions();
        const QFileDevice::Permissions disallowed =
            QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup |
            QFile::ReadOther | QFile::WriteOther | QFile::ExeOther;
        QCOMPARE(perms & disallowed, QFileDevice::Permissions());
        QVERIFY((perms & QFile::ReadOwner) != 0);
        QVERIFY((perms & QFile::WriteOwner) != 0);
#endif

        AccountList reader;
        reader.setListFilePath(path, false);
        QVERIFY(reader.loadList());
        QCOMPARE(reader.count(), 2);
        QVERIFY(reader.defaultAccount() != nullptr);
        QCOMPARE(reader.defaultAccount()->profileName(), u"TestMsa"_s);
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
    void testAuthDebugLogsNeverContainTokens();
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
    QNetworkReply::NetworkError m_error = QNetworkReply::NoError;
    int m_http_status = 0;
    QByteArray m_body;

protected:
    QNetworkReply* createRequest(Operation /*op*/, const QNetworkRequest& req,
                                 QIODevice* /*outgoing_data*/) override
    {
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

int main(int argc, char* argv[])
{
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
    {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }
    QApplication app(argc, argv);
    AccountTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "Account_test.moc"
