// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 flowln <flowlnlnln@gmail.com>
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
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
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Copyright 2013-2021 MultiMC Contributors
 *
 *      Licensed under the Apache License, Version 2.0 (the "License");
 *      you may not use this file except in compliance with the License.
 *      You may obtain a copy of the License at
 *
 *          http://www.apache.org/licenses/LICENSE-2.0
 *
 *      Unless required by applicable law or agreed to in writing, software
 *      distributed under the License is distributed on an "AS IS" BASIS,
 *      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *      See the License for the specific language governing permissions and
 *      limitations under the License.
 */

#include "TranslationsModel.h"
#include "Logging.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileSystemWatcher>
#include <QLibraryInfo>
#include <QLocale>
#include <QMap>
#include <QTranslator>
#include <QUrl>

#include <algorithm>
#include <cstddef>
#include <utility>

#include "FileSystem.h"
#include "settings/SettingsObject.h"
#include "net/NetJob.h"
#include "net/Download.h"
#include "net/HttpMetaCache.h"
#include "net/ChecksumValidator.h"
#include "BuildConfig.h"
#include "Json.h"

#include "POTranslator.h"

#include "Application.h"

using namespace Qt::StringLiterals;

namespace
{
const QLatin1String g_default_lang_code("en_US");
}  // namespace

enum class FileType
{
    NONE,
    QM,
    PO
};

struct Language
{
    Language()
    {
        updated = true;
    }
    Language(const QString& code)
        : key(code), locale(code), updated(code == g_default_lang_code)
    {
    }

    QString languageName() const
    {
        QString result;
        if (key == "ja_KANJI"_L1)
        {
            result = locale.nativeLanguageName() + QStringLiteral(" (漢字)");
        }
        else if (key == "es_UY"_L1)
        {
            result = QStringLiteral("español de Latinoamérica");
        }
        else
        {
            result = locale.nativeLanguageName();
        }

        if (result.isEmpty())
        {
            result = key;
        }
        return result;
    }

    float percentTranslated() const
    {
        if (total == 0)
        {
            return 100.0f;
        }
        return 100.0f * float(translated) / float(total);
    }

    void setTranslationStats(unsigned completed, unsigned missing,
                             unsigned guessed)
    {
        translated = completed;
        untranslated = missing;
        fuzzy = guessed;
        total = translated + untranslated + fuzzy;
    }

    bool isOfSameNameAs(const Language& other) const
    {
        return key == other.key;
    }

    bool isIdenticalTo(const Language& other) const
    {
        return (key == other.key && file_name == other.file_name &&
                file_size == other.file_size && file_sha1 == other.file_sha1 &&
                translated == other.translated && fuzzy == other.fuzzy &&
                total == other.total && localFileType == other.localFileType);
    }

    Language& apply(const Language& other)
    {
        if (!isOfSameNameAs(other))
        {
            return *this;
        }
        file_name = other.file_name;
        file_size = other.file_size;
        file_sha1 = other.file_sha1;
        translated = other.translated;
        fuzzy = other.fuzzy;
        total = other.total;
        localFileType = other.localFileType;
        return *this;
    }

    QString key;
    QLocale locale;
    bool updated;

    QString file_name = QString();
    std::size_t file_size = 0;
    QString file_sha1 = QString();

    unsigned translated = 0;
    unsigned untranslated = 0;
    unsigned fuzzy = 0;
    unsigned total = 0;

    FileType localFileType = FileType::NONE;
};

struct TranslationsModel::Private
{
    QDir m_dir;

    // initial state is just english
    QVector<Language> m_languages = {Language(g_default_lang_code)};

    QString m_selectedLanguage = g_default_lang_code;
    std::unique_ptr<QTranslator> m_qt_translator;
    std::unique_ptr<QTranslator> m_app_translator;

    QString m_downloadingTranslation;
    NetJob::Ptr m_dl_job;
    NetJob::Ptr m_index_job;
    QString m_nextDownload;

    QFileSystemWatcher* m_watcher = nullptr;

    const QString m_system_locale = QLocale::system().name();
    const QString m_system_language = m_system_locale.split(u'_').front();

    bool no_language_set = false;
    bool m_local_files_loaded = false;
};

TranslationsModel::TranslationsModel(const QString& path, QObject* parent)
    : QAbstractListModel(parent)
{
    d.reset(new Private);
    d->m_dir.setPath(path);
}

TranslationsModel::~TranslationsModel()
{
}

void TranslationsModel::ensureLocalFilesLoaded()
{
    if (d->m_local_files_loaded)
    {
        return;
    }
    d->m_local_files_loaded = true;
    FS::ensureFolderPathExists(d->m_dir.path());
    reloadLocalFiles(false);

    d->m_watcher = new QFileSystemWatcher(this);
    connect(d->m_watcher, &QFileSystemWatcher::directoryChanged, this,
            &TranslationsModel::translationDirChanged);
    d->m_watcher->addPath(d->m_dir.canonicalPath());
}

void TranslationsModel::translationDirChanged(const QString& path)
{
    qCDebug(lcLauncher) << "Dir changed:" << path;
    if (!d->no_language_set)
    {
        reloadLocalFiles(true);
    }
    selectLanguage(selectedLanguage());
}

void TranslationsModel::indexReceived()
{
    qCDebug(lcLauncher) << "Got translations index!";
    d->m_index_job.reset();

    if (d->no_language_set)
    {
        reloadLocalFiles(true);

        QString language = d->m_system_locale;
        const auto language_it = findLanguage(language);

        if (language_it == d->m_languages.end())
        {
            language = d->m_system_language;
        }
        selectLanguage(language);
        if (selectedLanguage() != g_default_lang_code)
        {
            updateLanguage(selectedLanguage());
        }
        APPLICATION->settings()->set(u"Language"_s, selectedLanguage());
        d->no_language_set = false;
    }
    else
    {
        if (d->m_languages.size() <= 1)
        {
            reloadLocalFiles(true);
        }
        if (d->m_selectedLanguage != g_default_lang_code)
        {
            downloadTranslation(d->m_selectedLanguage);
        }
    }
}

namespace
{
Result<> parseIndexJson(const QByteArray& data,
                        QMap<QString, Language>& languages)
{
    auto toplevel_doc = Json::requireDocument(data);
    if (!toplevel_doc)
    {
        return Unexpected(std::move(toplevel_doc).error());
    }
    auto doc_res = Json::requireObject(toplevel_doc.value());
    if (!doc_res)
    {
        return Unexpected(std::move(doc_res).error());
    }
    const QJsonObject doc = std::move(doc_res).value();
    auto file_type = Json::requireString(doc, "file_type");
    if (!file_type)
    {
        return Unexpected(std::move(file_type).error());
    }
    if (file_type.value() != "MMC-TRANSLATION-INDEX"_L1)
    {
        qCCritical(lcLauncher)
            << "Translations Download Failed: index file is of "
               "unknown file type"
            << file_type.value();
        return {};
    }
    auto version = Json::requireInteger(doc, "version");
    if (!version)
    {
        return Unexpected(std::move(version).error());
    }
    if (version.value() > 2)
    {
        qCCritical(lcLauncher)
            << "Translations Download Failed: index file is of "
               "unknown format version"
            << version.value();
        return {};
    }
    auto language_objects_res = Json::requireObject(doc, "languages");
    if (!language_objects_res)
    {
        return Unexpected(std::move(language_objects_res).error());
    }
    const QJsonObject language_objects =
        std::move(language_objects_res).value();
    for (auto iter = language_objects.begin(); iter != language_objects.end();
         iter++)
    {
        Language language(iter.key());

        auto language_object_res = Json::requireObject(iter.value());
        if (!language_object_res)
        {
            return Unexpected(std::move(language_object_res).error());
        }
        const QJsonObject language_object =
            std::move(language_object_res).value();
        language.setTranslationStats(
            Json::ensureInteger(language_object, "translated", 0),
            Json::ensureInteger(language_object, "untranslated", 0),
            Json::ensureInteger(language_object, "fuzzy", 0));
        auto file_name = Json::requireString(language_object, "file");
        if (!file_name)
        {
            return Unexpected(std::move(file_name).error());
        }
        auto file_sha1 = Json::requireString(language_object, "sha1");
        if (!file_sha1)
        {
            return Unexpected(std::move(file_sha1).error());
        }
        auto file_size = Json::requireInteger(language_object, "size");
        if (!file_size)
        {
            return Unexpected(std::move(file_size).error());
        }
        language.file_name = std::move(file_name).value();
        language.file_sha1 = std::move(file_sha1).value();
        language.file_size = file_size.value();

        languages.insert(language.key, language);
    }
    return {};
}

void readIndex(const QString& path, QMap<QString, Language>& languages)
{
    if (!QFile::exists(path))
    {
        return;
    }

    const auto data = FS::read(path);
    if (!data)
    {
        qCCritical(lcLauncher)
            << "Translations Download Failed: index file not readable:"
            << data.error();
        return;
    }

    if (const auto res = parseIndexJson(data.value(), languages); !res)
    {
        qCCritical(lcLauncher)
            << "Translations Download Failed: index file could not be "
               "parsed as json:"
            << res.error();
    }
}

struct LanguageSortEntry
{
    Language m_language;
    int m_rank = 2;
    QString m_sort_name;
};

bool languageSortEntryLess(const LanguageSortEntry& first,
                           const LanguageSortEntry& second)
{
    if (first.m_rank != second.m_rank)
    {
        return first.m_rank < second.m_rank;
    }
    return first.m_sort_name < second.m_sort_name;
}
}  // namespace

void TranslationsModel::reloadLocalFiles(bool notify)
{
    QMap<QString, Language> languages = {
        {g_default_lang_code, Language(g_default_lang_code)}};

    readIndex(d->m_dir.absoluteFilePath(u"index_v2.json"_s), languages);
    const auto entries = d->m_dir.entryInfoList(
        {u"mmc_*.qm"_s, u"*.po"_s}, QDir::Files | QDir::NoDotAndDotDot);
    for (const auto& entry : entries)
    {
        const QString complete_suffix = entry.completeSuffix();
        QString language_code;
        FileType file_type = FileType::NONE;
        if (complete_suffix == "qm"_L1)
        {
            language_code = entry.baseName().remove(0, 4);
            file_type = FileType::QM;
        }
        else if (complete_suffix == "po"_L1)
        {
            language_code = entry.baseName();
            file_type = FileType::PO;
        }
        else
        {
            continue;
        }

        const auto language_it = languages.find(language_code);
        if (language_it != languages.end())
        {
            auto& language = *language_it;
            if (int(file_type) > int(language.localFileType))
            {
                language.localFileType = file_type;
            }
        }
        else
        {
            if (file_type == FileType::PO)
            {
                Language local_language(language_code);
                local_language.localFileType = FileType::PO;
                languages.insert(language_code, local_language);
            }
        }
    }

    if (!notify)
    {
        QVector<LanguageSortEntry> sorted;
        sorted.reserve(languages.size());
        for (auto it = languages.begin(); it != languages.end(); ++it)
        {
            LanguageSortEntry entry;
            entry.m_rank = languageRank(it.value());
            entry.m_sort_name = it.value().languageName().toLower();
            entry.m_language = std::move(it.value());
            sorted.push_back(std::move(entry));
        }
        std::sort(sorted.begin(), sorted.end(), languageSortEntryLess);

        beginResetModel();
        d->m_languages.clear();
        d->m_languages.reserve(sorted.size());
        for (auto& entry : sorted)
        {
            d->m_languages.push_back(std::move(entry.m_language));
        }
        endResetModel();
        return;
    }

    // changed and removed languages
    for (auto iter = d->m_languages.begin(); iter != d->m_languages.end();)
    {
        auto& language = *iter;
        const auto row = iter - d->m_languages.begin();

        const auto updated_language_it = languages.find(language.key);
        if (updated_language_it != languages.end())
        {
            if (language.isIdenticalTo(*updated_language_it))
            {
                languages.remove(language.key);
            }
            else
            {
                language.apply(*updated_language_it);
                Q_EMIT dataChanged(index(row), index(row));
                languages.remove(language.key);
            }
            iter++;
        }
        else
        {
            beginRemoveRows(QModelIndex(), row, row);
            iter = d->m_languages.erase(iter);
            endRemoveRows();
        }
    }
    // added languages
    if (languages.isEmpty())
    {
        return;
    }
    for (const auto& language : std::as_const(languages))
    {
        const int row = findInsertRow(language);
        beginInsertRows(QModelIndex(), row, row);
        d->m_languages.insert(row, language);
        endInsertRows();
    }
}

int TranslationsModel::findInsertRow(const Language& language) const
{
    int low = 0;
    int high = d->m_languages.size();
    while (low < high)
    {
        const int mid = low + (high - low) / 2;
        if (languageLess(d->m_languages.at(mid), language))
        {
            low = mid + 1;
        }
        else
        {
            high = mid;
        }
    }
    return low;
}

int TranslationsModel::languageRank(const Language& language) const
{
    if (language.key == d->m_system_locale)
    {
        return 0;
    }
    if (language.key == d->m_system_language)
    {
        return 1;
    }
    return 2;
}

bool TranslationsModel::languageLess(const Language& first,
                                     const Language& second) const
{
    const int first_rank = languageRank(first);
    const int second_rank = languageRank(second);
    if (first_rank != second_rank)
    {
        return first_rank < second_rank;
    }
    return first.languageName().toLower() < second.languageName().toLower();
}

namespace
{
enum class TranslationColumn
{
    Language,
    Completeness
};
}  // namespace

QVariant TranslationsModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid())
    {
        return QVariant();
    }

    const int row = index.row();
    if (row < 0 || row >= d->m_languages.size())
    {
        return QVariant();
    }

    const auto& language = d->m_languages[row];
    switch (role)
    {
        case Qt::DisplayRole:
        {
            const auto column = static_cast<TranslationColumn>(index.column());
            switch (column)
            {
                case TranslationColumn::Language:
                    return language.languageName();
                case TranslationColumn::Completeness:
                    return u"%1%"_s.arg(language.percentTranslated(), 3, 'f',
                                        1);
                default:
                    return QVariant();
            }
        }
        case Qt::ToolTipRole:
            return tr("%1:\n%2 translated\n%3 fuzzy\n%4 total")
                .arg(language.key, QString::number(language.translated),
                     QString::number(language.fuzzy),
                     QString::number(language.total));
        case Qt::UserRole:
            return language.key;
        default:
            return QVariant();
    }
}

QVariant TranslationsModel::headerData(int section, Qt::Orientation orientation,
                                       int role) const
{
    const auto column = static_cast<TranslationColumn>(section);
    if (role == Qt::DisplayRole)
    {
        switch (column)
        {
            case TranslationColumn::Language:
            {
                return tr("Language");
            }
            case TranslationColumn::Completeness:
            {
                return tr("Completeness");
            }
        }
    }
    else if (role == Qt::ToolTipRole)
    {
        switch (column)
        {
            case TranslationColumn::Language:
            {
                return tr("The native language name.");
            }
            case TranslationColumn::Completeness:
            {
                return tr(
                    "Completeness is the percentage of fully translated "
                    "strings, not counting automatically guessed ones.");
            }
        }
    }
    return QAbstractListModel::headerData(section, orientation, role);
}

int TranslationsModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : d->m_languages.size();
}

int TranslationsModel::columnCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : 2;
}

QVector<Language>::iterator TranslationsModel::findLanguage(const QString& key)
{
    for (auto iter = d->m_languages.begin(); iter != d->m_languages.end();
         ++iter)
    {
        if (iter->key == key)
        {
            return iter;
        }
    }
    return d->m_languages.end();
}

QVector<Language>::const_iterator TranslationsModel::findLanguage(
    const QString& key) const
{
    for (auto iter = d->m_languages.cbegin(); iter != d->m_languages.cend();
         ++iter)
    {
        if (iter->key == key)
        {
            return iter;
        }
    }
    return d->m_languages.cend();
}

bool TranslationsModel::selectLanguage(const QString& key, bool initial)
{
    if (key.isEmpty())
    {
        d->no_language_set = true;
    }
    else if (key != g_default_lang_code)
    {
        ensureLocalFilesLoaded();
    }

    const auto language_it = findLanguage(key);

    QString language_code;
    if (language_it == d->m_languages.end())
    {
        qCWarning(lcLauncher) << "Selected invalid language" << key
                              << ", defaulting to" << g_default_lang_code;
        language_code = g_default_lang_code;
    }
    else
    {
        language_code = language_it->key;
    }

    // uninstall existing translators if there are any
    QCoreApplication::removeTranslator(d->m_app_translator.get());
    d->m_app_translator.reset();
    QCoreApplication::removeTranslator(d->m_qt_translator.get());
    d->m_qt_translator.reset();

    // QLocale::setDefault() is not thread-safe in Qt 6; only update the global
    // default locale during single-threaded startup when a language is set.
    if (initial && !d->no_language_set)
    {
        QLocale::setDefault(QLocale(language_code));
    }

    // if it's the default UI language, finish
    if (language_code == g_default_lang_code)
    {
        d->m_selectedLanguage = language_code;
        return true;
    }

    // otherwise install new translations
    bool successful = false;
    // FIXME: this is likely never present. FIX IT.
    d->m_qt_translator.reset(new QTranslator());
    do
    {
        if (!d->m_qt_translator->load(
                u"qt_"_s + language_code,
                QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
        {
            break;
        }
        qCDebug(lcLauncher) << "Loading Qt Language File for"
                            << language_code.toLocal8Bit().constData() << "...";
        if (!QCoreApplication::installTranslator(d->m_qt_translator.get()))
        {
            qCCritical(lcLauncher) << "Loading Qt Language File failed.";
            break;
        }
        successful = true;
    } while (0);

    if (!successful)
    {
        d->m_qt_translator.reset();
    }

    bool app_installed = false;
    do
    {
        if (language_it->localFileType == FileType::PO)
        {
            qCDebug(lcLauncher)
                << "Loading Application Language File for"
                << language_code.toLocal8Bit().constData() << "...";
            auto po_translator = std::make_unique<POTranslator>(
                FS::pathCombine(d->m_dir.path(), language_code + u".po"_s));
            if (po_translator->isEmpty())
            {
                qCCritical(lcLauncher)
                    << "Loading Application Language File failed.";
                break;
            }
            if (!QCoreApplication::installTranslator(po_translator.get()))
            {
                qCCritical(lcLauncher)
                    << "Installing Application Language File failed.";
                break;
            }
            d->m_app_translator = std::move(po_translator);
        }
        else if (language_it->localFileType == FileType::QM)
        {
            d->m_app_translator.reset(new QTranslator());
            if (!d->m_app_translator->load(u"mmc_"_s + language_code,
                                           d->m_dir.path()))
            {
                break;
            }
            qCDebug(lcLauncher)
                << "Loading Application Language File for"
                << language_code.toLocal8Bit().constData() << "...";
            if (!QCoreApplication::installTranslator(d->m_app_translator.get()))
            {
                qCCritical(lcLauncher)
                    << "Installing Application Language File failed.";
                break;
            }
        }
        else
        {
            break;
        }
        app_installed = true;
    } while (0);

    if (app_installed)
    {
        successful = true;
    }
    else
    {
        d->m_app_translator.reset();
    }
    d->m_selectedLanguage = language_code;
    return successful;
}

QModelIndex TranslationsModel::selectedIndex() const
{
    const auto found = findLanguage(d->m_selectedLanguage);
    if (found != d->m_languages.cend())
    {
        return index(found - d->m_languages.cbegin(), 0, QModelIndex());
    }
    return QModelIndex();
}

QString TranslationsModel::selectedLanguage() const
{
    return d->m_selectedLanguage;
}

bool TranslationsModel::needsStartupIndexDownload() const
{
    return d->no_language_set || d->m_selectedLanguage != g_default_lang_code;
}

void TranslationsModel::downloadIndex(bool force)
{
    ensureLocalFilesLoaded();
    if (d->m_index_job || d->m_dl_job)
    {
        return;
    }
    MetaEntryPtr entry = APPLICATION->metacache()->resolveEntry(
        u"translations"_s, u"index_v2.json"_s);
    if (force)
    {
        entry->setStale(true);
    }
    if (!entry->isStale())
    {
        if (d->no_language_set)
        {
            indexReceived();
        }
        else if (d->m_selectedLanguage != g_default_lang_code)
        {
            downloadTranslation(d->m_selectedLanguage);
        }
        return;
    }
    qCDebug(lcLauncher) << "Downloading Translations Index...";
    d->m_index_job.reset(
        new NetJob(u"Translations Index"_s, APPLICATION->network()));
    auto index_task = Net::Download::makeCached(
        QUrl(BuildConfig.TRANSLATIONS_BASE_URL + u"index_v2.json"_s), entry);
    d->m_index_job->addNetAction(std::move(index_task));
    connect(d->m_index_job.get(), &NetJob::failed, this,
            &TranslationsModel::indexFailed);
    connect(d->m_index_job.get(), &NetJob::succeeded, this,
            &TranslationsModel::indexReceived);
    d->m_index_job->start();
}

void TranslationsModel::updateLanguage(const QString& key)
{
    if (key == g_default_lang_code)
    {
        qCWarning(lcLauncher) << "Cannot update builtin language" << key;
        return;
    }
    const auto found = findLanguage(key);
    if (found == d->m_languages.end())
    {
        qCWarning(lcLauncher) << "Cannot update invalid language" << key;
        return;
    }
    if (!found->updated)
    {
        downloadTranslation(key);
    }
}

void TranslationsModel::downloadTranslation(const QString& key)
{
    if (d->m_dl_job)
    {
        d->m_nextDownload = key;
        return;
    }
    const auto language = findLanguage(key);
    if (language == d->m_languages.end())
    {
        qCWarning(lcLauncher)
            << "Will not download an unknown translation" << key;
        return;
    }
    if (language->file_name.isEmpty())
    {
        qCWarning(lcLauncher)
            << "Will not download translation with no remote file" << key;
        return;
    }

    d->m_downloadingTranslation = key;
    MetaEntryPtr entry = APPLICATION->metacache()->resolveEntry(
        u"translations"_s, u"mmc_"_s + key + u".qm"_s);
    entry->setStale(true);

    auto download = Net::Download::makeCached(
        QUrl(BuildConfig.TRANSLATIONS_BASE_URL + language->file_name), entry);
    const QByteArray raw_hash =
        QByteArray::fromHex(language->file_sha1.toLatin1());
    download->addValidator(
        new Net::ChecksumValidator(QCryptographicHash::Sha1, raw_hash));
    download->setExpectedSize(language->file_size);

    d->m_dl_job.reset(
        new NetJob(u"Translation for "_s + key, APPLICATION->network()));
    d->m_dl_job->addNetAction(std::move(download));

    connect(d->m_dl_job.get(), &NetJob::succeeded, this,
            &TranslationsModel::dlGood);
    connect(d->m_dl_job.get(), &NetJob::failed, this,
            &TranslationsModel::dlFailed);

    d->m_dl_job->start();
}

void TranslationsModel::downloadNext()
{
    if (!d->m_nextDownload.isEmpty())
    {
        downloadTranslation(d->m_nextDownload);
        d->m_nextDownload.clear();
    }
}

void TranslationsModel::dlFailed(QString reason)
{
    qCCritical(lcLauncher) << "Translations Download Failed:" << reason;
    d->m_dl_job.reset();
    downloadNext();
}

void TranslationsModel::dlGood()
{
    qCDebug(lcLauncher) << "Got translation:" << d->m_downloadingTranslation;

    const auto language = findLanguage(d->m_downloadingTranslation);
    if (language != d->m_languages.end())
    {
        language->updated = true;
    }

    if (d->m_downloadingTranslation == d->m_selectedLanguage)
    {
        selectLanguage(d->m_selectedLanguage);
    }
    d->m_dl_job.reset();
    downloadNext();
}

void TranslationsModel::indexFailed(QString reason)
{
    qCCritical(lcLauncher) << "Translations Index Download Failed:" << reason;
    d->m_index_job.reset();

    if (d->no_language_set)
    {
        reloadLocalFiles();

        QString language = d->m_system_locale;
        auto language_it = findLanguage(language);
        if (language_it == d->m_languages.end())
        {
            language = d->m_system_language;
            language_it = findLanguage(language);
        }

        if (language_it != d->m_languages.end() &&
            (language_it->localFileType != FileType::NONE ||
             language_it->key == g_default_lang_code))
        {
            selectLanguage(language);
            APPLICATION->settings()->set(u"Language"_s, selectedLanguage());
            d->no_language_set = false;
        }
        else
        {
            selectLanguage(g_default_lang_code);
        }
    }
}

#include "moc_TranslationsModel.cpp"
