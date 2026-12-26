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

#include <QCoreApplication>
#include <QTranslator>
#include <QLocale>
#include <QDir>
#include <QLibraryInfo>
#include <QDebug>
#include <QFileSystemWatcher>
#include <QMap>
#include <QByteArray>
#include <QUrl>
#include <QCryptographicHash>

#include <cstddef>
#include <utility>

#include "FileSystem.h"
#include "Exception.h"
#include "net/NetJob.h"
#include "net/Download.h"
#include "net/HttpMetaCache.h"
#include "net/ChecksumValidator.h"
#include "BuildConfig.h"
#include "Json.h"

#include "POTranslator.h"

#include "Application.h"

using namespace Qt::StringLiterals;

const static QLatin1String defaultLangCode("en_US");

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
    Language(const QString& _key)
    {
        key = _key;
        locale = QLocale(key);
        updated = (key == defaultLangCode);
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

    void setTranslationStats(unsigned _translated, unsigned _untranslated,
                             unsigned _fuzzy)
    {
        translated = _translated;
        untranslated = _untranslated;
        fuzzy = _fuzzy;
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

    Language& apply(Language& other)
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
    QVector<Language> m_languages = {Language(defaultLangCode)};

    QString m_selectedLanguage = defaultLangCode;
    std::unique_ptr<QTranslator> m_qt_translator;
    std::unique_ptr<QTranslator> m_app_translator;

    QString m_downloadingTranslation;
    NetJob::Ptr m_dl_job;
    NetJob::Ptr m_index_job;
    QString m_nextDownload;

    QFileSystemWatcher* watcher;

    const QString m_system_locale = QLocale::system().name();
    const QString m_system_language = m_system_locale.split(u'_').front();

    bool no_language_set = false;
};

TranslationsModel::TranslationsModel(QString path, QObject* parent)
    : QAbstractListModel(parent)
{
    d.reset(new Private);
    d->m_dir.setPath(path);
    FS::ensureFolderPathExists(path);
    reloadLocalFiles();

    d->watcher = new QFileSystemWatcher(this);
    connect(d->watcher, &QFileSystemWatcher::directoryChanged, this,
            &TranslationsModel::translationDirChanged);
    d->watcher->addPath(d->m_dir.canonicalPath());
}

TranslationsModel::~TranslationsModel()
{
}

void TranslationsModel::translationDirChanged(const QString& path)
{
    qCDebug(lcLauncher) << "Dir changed:" << path;
    if (!d->no_language_set)
    {
        reloadLocalFiles();
    }
    selectLanguage(selectedLanguage());
}

void TranslationsModel::indexReceived()
{
    qCDebug(lcLauncher) << "Got translations index!";
    d->m_index_job.reset();

    if (d->no_language_set)
    {
        reloadLocalFiles();

        auto language = d->m_system_locale;
        auto languageIterator = findLanguage(language);

        if (languageIterator == d->m_languages.end())
        {
            language = d->m_system_language;
        }
        selectLanguage(language);
        if (selectedLanguage() != defaultLangCode)
        {
            updateLanguage(selectedLanguage());
        }
        APPLICATION->settings()->set(u"Language"_s, selectedLanguage());
        d->no_language_set = false;
    }

    else if (d->m_selectedLanguage != defaultLangCode)
    {
        downloadTranslation(d->m_selectedLanguage);
    }
}

namespace
{
void readIndex(const QString& path, QMap<QString, Language>& languages)
{
    QByteArray data;
    try
    {
        data = FS::read(path);
    }
    catch (const Exception&)
    {
        qCCritical(lcLauncher) << "Translations Download Failed: index file not readable";
        return;
    }

    try
    {
        auto toplevel_doc = Json::requireDocument(data);
        auto doc = Json::requireObject(toplevel_doc);
        auto file_type = Json::requireString(doc, "file_type");
        if (file_type != "MMC-TRANSLATION-INDEX"_L1)
        {
            qCCritical(lcLauncher) << "Translations Download Failed: index file is of "
                           "unknown file type"
                        << file_type;
            return;
        }
        auto version = Json::requireInteger(doc, "version");
        if (version > 2)
        {
            qCCritical(lcLauncher) << "Translations Download Failed: index file is of "
                           "unknown format version"
                        << version;
            return;
        }
        auto langObjs = Json::requireObject(doc, "languages");
        for (auto iter = langObjs.begin(); iter != langObjs.end(); iter++)
        {
            Language lang(iter.key());

            auto langObj = Json::requireObject(iter.value());
            lang.setTranslationStats(
                Json::ensureInteger(langObj, "translated", 0),
                Json::ensureInteger(langObj, "untranslated", 0),
                Json::ensureInteger(langObj, "fuzzy", 0));
            lang.file_name = Json::requireString(langObj, "file");
            lang.file_sha1 = Json::requireString(langObj, "sha1");
            lang.file_size = Json::requireInteger(langObj, "size");

            languages.insert(lang.key, lang);
        }
    }
    catch (Json::JsonException&)
    {
        qCCritical(lcLauncher) << "Translations Download Failed: index file could not be "
                       "parsed as json";
    }
}
}  // namespace

void TranslationsModel::reloadLocalFiles()
{
    QMap<QString, Language> languages = {
        {defaultLangCode, Language(defaultLangCode)}};

    readIndex(d->m_dir.absoluteFilePath(u"index_v2.json"_s), languages);
    auto entries = d->m_dir.entryInfoList({u"mmc_*.qm"_s, u"*.po"_s},
                                          QDir::Files | QDir::NoDotAndDotDot);
    for (auto& entry : entries)
    {
        auto completeSuffix = entry.completeSuffix();
        QString langCode;
        FileType fileType = FileType::NONE;
        if (completeSuffix == "qm"_L1)
        {
            langCode = entry.baseName().remove(0, 4);
            fileType = FileType::QM;
        }
        else if (completeSuffix == "po"_L1)
        {
            langCode = entry.baseName();
            fileType = FileType::PO;
        }
        else
        {
            continue;
        }

        auto langIter = languages.find(langCode);
        if (langIter != languages.end())
        {
            auto& language = *langIter;
            if (int(fileType) > int(language.localFileType))
            {
                language.localFileType = fileType;
            }
        }
        else
        {
            if (fileType == FileType::PO)
            {
                Language localFound(langCode);
                localFound.localFileType = FileType::PO;
                languages.insert(langCode, localFound);
            }
        }
    }

    // changed and removed languages
    for (auto iter = d->m_languages.begin(); iter != d->m_languages.end();)
    {
        auto& language = *iter;
        auto row = iter - d->m_languages.begin();

        auto updatedLanguageIter = languages.find(language.key);
        if (updatedLanguageIter != languages.end())
        {
            if (language.isIdenticalTo(*updatedLanguageIter))
            {
                languages.remove(language.key);
            }
            else
            {
                language.apply(*updatedLanguageIter);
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
    const int rankA = languageRank(first);
    const int rankB = languageRank(second);
    if (rankA != rankB)
    {
        return rankA < rankB;
    }
    return first.languageName().toLower() < second.languageName().toLower();
}

namespace
{
enum class Column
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

    int row = index.row();
    if (row < 0 || row >= d->m_languages.size())
    {
        return QVariant();
    }

    auto& lang = d->m_languages[row];
    switch (role)
    {
        case Qt::DisplayRole:
        {
            auto column = static_cast<Column>(index.column());
            switch (column)
            {
                case Column::Language:
                    return lang.languageName();
                case Column::Completeness:
                    return u"%1%"_s.arg(lang.percentTranslated(), 3, 'f',
                                              1);
                default:
                    return QVariant();
            }
        }
        case Qt::ToolTipRole:
            return tr("%1:\n%2 translated\n%3 fuzzy\n%4 total")
                .arg(lang.key, QString::number(lang.translated),
                     QString::number(lang.fuzzy), QString::number(lang.total));
        case Qt::UserRole:
            return lang.key;
        default:
            return QVariant();
    }
}

QVariant TranslationsModel::headerData(int section, Qt::Orientation orientation,
                                       int role) const
{
    auto column = static_cast<Column>(section);
    if (role == Qt::DisplayRole)
    {
        switch (column)
        {
            case Column::Language:
            {
                return tr("Language");
            }
            case Column::Completeness:
            {
                return tr("Completeness");
            }
        }
    }
    else if (role == Qt::ToolTipRole)
    {
        switch (column)
        {
            case Column::Language:
            {
                return tr("The native language name.");
            }
            case Column::Completeness:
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

bool TranslationsModel::selectLanguage(QString key, bool initial)
{
    QString& langCode = key;
    auto langIterator = findLanguage(key);

    if (langCode.isEmpty())
    {
        d->no_language_set = true;
    }

    if (langIterator == d->m_languages.end())
    {
        qCWarning(lcLauncher) << "Selected invalid language" << key << ", defaulting to"
                   << defaultLangCode;
        langCode = defaultLangCode;
    }
    else
    {
        langCode = langIterator->key;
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
        QLocale::setDefault(QLocale(langCode));
    }

    // if it's the default UI language, finish
    if (langCode == defaultLangCode)
    {
        d->m_selectedLanguage = langCode;
        return true;
    }

    // otherwise install new translations
    bool successful = false;
    // FIXME: this is likely never present. FIX IT.
    d->m_qt_translator.reset(new QTranslator());
    do
    {
        if (!d->m_qt_translator->load(
                u"qt_"_s + langCode,
                QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
        {
            break;
        }
        qCDebug(lcLauncher) << "Loading Qt Language File for"
                 << langCode.toLocal8Bit().constData() << "...";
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
        if (langIterator->localFileType == FileType::PO)
        {
            qCDebug(lcLauncher) << "Loading Application Language File for"
                     << langCode.toLocal8Bit().constData() << "...";
            auto poTranslator = std::make_unique<POTranslator>(
                FS::pathCombine(d->m_dir.path(), langCode + u".po"_s));
            if (poTranslator->isEmpty())
            {
                qCCritical(lcLauncher) << "Loading Application Language File failed.";
                break;
            }
            if (!QCoreApplication::installTranslator(poTranslator.get()))
            {
                qCCritical(lcLauncher) << "Installing Application Language File failed.";
                break;
            }
            d->m_app_translator = std::move(poTranslator);
        }
        else if (langIterator->localFileType == FileType::QM)
        {
            d->m_app_translator.reset(new QTranslator());
            if (!d->m_app_translator->load(u"mmc_"_s + langCode, d->m_dir.path()))
            {
                break;
            }
            qCDebug(lcLauncher) << "Loading Application Language File for"
                     << langCode.toLocal8Bit().constData() << "...";
            if (!QCoreApplication::installTranslator(d->m_app_translator.get()))
            {
                qCCritical(lcLauncher) << "Installing Application Language File failed.";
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
    d->m_selectedLanguage = langCode;
    return successful;
}

QModelIndex TranslationsModel::selectedIndex()
{
    auto found = findLanguage(d->m_selectedLanguage);
    if (found != d->m_languages.end())
    {
        return index(found - d->m_languages.begin(), 0, QModelIndex());
    }
    return QModelIndex();
}

QString TranslationsModel::selectedLanguage()
{
    return d->m_selectedLanguage;
}

void TranslationsModel::downloadIndex()
{
    if (d->m_index_job || d->m_dl_job)
    {
        return;
    }
    qCDebug(lcLauncher) << "Downloading Translations Index...";
    d->m_index_job.reset(
        new NetJob(u"Translations Index"_s, APPLICATION->network()));
    MetaEntryPtr entry =
        APPLICATION->metacache()->resolveEntry(u"translations"_s, u"index_v2.json"_s);
    entry->setStale(true);
    auto indexTask = Net::Download::makeCached(
        QUrl(BuildConfig.TRANSLATIONS_BASE_URL + u"index_v2.json"_s), entry);
    d->m_index_job->addNetAction(std::move(indexTask));
    connect(d->m_index_job.get(), &NetJob::failed, this,
            &TranslationsModel::indexFailed);
    connect(d->m_index_job.get(), &NetJob::succeeded, this,
            &TranslationsModel::indexReceived);
    d->m_index_job->start();
}

void TranslationsModel::updateLanguage(QString key)
{
    if (key == defaultLangCode)
    {
        qCWarning(lcLauncher) << "Cannot update builtin language" << key;
        return;
    }
    auto found = findLanguage(key);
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

void TranslationsModel::downloadTranslation(QString key)
{
    if (d->m_dl_job)
    {
        d->m_nextDownload = key;
        return;
    }
    auto lang = findLanguage(key);
    if (lang == d->m_languages.end())
    {
        qCWarning(lcLauncher) << "Will not download an unknown translation" << key;
        return;
    }
    if (lang->file_name.isEmpty())
    {
        qCWarning(lcLauncher) << "Will not download translation with no remote file"
                   << key;
        return;
    }

    d->m_downloadingTranslation = key;
    MetaEntryPtr entry = APPLICATION->metacache()->resolveEntry(
        u"translations"_s, u"mmc_"_s + key + u".qm"_s);
    entry->setStale(true);

    auto dl = Net::Download::makeCached(
        QUrl(BuildConfig.TRANSLATIONS_BASE_URL + lang->file_name), entry);
    auto rawHash = QByteArray::fromHex(lang->file_sha1.toLatin1());
    dl->addValidator(
        new Net::ChecksumValidator(QCryptographicHash::Sha1, rawHash));
    dl->setExpectedSize(lang->file_size);

    d->m_dl_job.reset(
        new NetJob(u"Translation for "_s + key, APPLICATION->network()));
    d->m_dl_job->addNetAction(std::move(dl));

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

    auto lang = findLanguage(d->m_downloadingTranslation);
    if (lang != d->m_languages.end())
    {
        lang->updated = true;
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

        auto language = d->m_system_locale;
        auto languageIterator = findLanguage(language);
        if (languageIterator == d->m_languages.end())
        {
            language = d->m_system_language;
            languageIterator = findLanguage(language);
        }

        if (languageIterator != d->m_languages.end() &&
            (languageIterator->localFileType != FileType::NONE ||
             languageIterator->key == defaultLangCode))
        {
            selectLanguage(language);
            APPLICATION->settings()->set(u"Language"_s, selectedLanguage());
            d->no_language_set = false;
        }
        else
        {
            selectLanguage(defaultLangCode);
        }
    }
}

#include "moc_TranslationsModel.cpp"
