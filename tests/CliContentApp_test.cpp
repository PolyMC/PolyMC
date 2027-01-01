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

#include "Application.h"
#include "FileSystem.h"
#include "InstanceList.h"
#include "cli/ContentCommands.h"
#include "cli/Registry.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "minecraft/mod/ResourceFolderModel.h"
#include "modplatform/ContentTasks.h"
#include "ui/dialogs/ModUpdateDialog.h"

#include <QCryptographicHash>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMutex>
#include <QMutexLocker>
#include <QPushButton>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QThread>
#include <QTimer>
#include <QWaitCondition>

#include <atomic>
#include <cstdio>
#include <memory>
#include <vector>

#ifdef Q_OS_WIN
#include <io.h>
#else
#include <unistd.h>
#endif

using namespace Qt::StringLiterals;

namespace
{

struct ArgvBuilder
{
    std::vector<QByteArray> m_storage;
    std::vector<char*> m_ptrs;
    int m_argc = 0;

    explicit ArgvBuilder(const QStringList& args)
    {
        m_storage.reserve(static_cast<size_t>(args.size()));
        m_ptrs.reserve(static_cast<size_t>(args.size()));
        for (const QString& arg : args)
        {
            m_storage.push_back(arg.toLocal8Bit());
            m_ptrs.push_back(m_storage.back().data());
        }
        m_argc = static_cast<int>(m_ptrs.size());
    }
};

class FdCapture
{
public:
    explicit FdCapture(FILE* stream = stdout) : m_stream(stream)
    {
    }
    ~FdCapture()
    {
        restore();
    }
    FdCapture(const FdCapture&) = delete;
    FdCapture& operator=(const FdCapture&) = delete;

    bool start()
    {
        if (!m_file.open())
        {
            return false;
        }
        std::fflush(m_stream);
#ifdef Q_OS_WIN
        const int target_fd = _fileno(m_stream);
        m_saved_fd = _dup(target_fd);
        if (m_saved_fd < 0 || _dup2(m_file.handle(), target_fd) < 0)
        {
            return false;
        }
#else
        const int target_fd = ::fileno(m_stream);
        m_saved_fd = ::dup(target_fd);
        if (m_saved_fd < 0 || ::dup2(m_file.handle(), target_fd) < 0)
        {
            return false;
        }
#endif
        return true;
    }

    QByteArray finish()
    {
        restore();
        QFile reader(m_file.fileName());
        if (!reader.open(QIODevice::ReadOnly))
        {
            return {};
        }
        return reader.readAll();
    }

private:
    void restore()
    {
        if (m_saved_fd < 0)
        {
            return;
        }
        std::fflush(m_stream);
#ifdef Q_OS_WIN
        _dup2(m_saved_fd, _fileno(m_stream));
        _close(m_saved_fd);
#else
        ::dup2(m_saved_fd, ::fileno(m_stream));
        ::close(m_saved_fd);
#endif
        m_saved_fd = -1;
    }

    FILE* m_stream = stdout;
    QTemporaryFile m_file;
    int m_saved_fd = -1;
};

QByteArray httpResponse(const QByteArray& status,
                        const QByteArray& content_type,
                        const QByteArray& body)
{
    QByteArray out = "HTTP/1.1 " + status + "\r\nContent-Type: " +
                     content_type + "\r\nContent-Length: " +
                     QByteArray::number(body.size()) +
                     "\r\nConnection: close\r\n\r\n";
    out.append(body);
    return out;
}

QString sha512Hex(QByteArrayView data)
{
    return QString::fromLatin1(
        QCryptographicHash::hash(data, QCryptographicHash::Sha512).toHex());
}

QByteArray projectJson(const QString& id, const QString& slug,
                       const QString& title)
{
    QJsonObject obj;
    obj.insert(u"id"_s, id);
    obj.insert(u"slug"_s, slug);
    obj.insert(u"title"_s, title);
    obj.insert(u"description"_s, u"Mock mod"_s);
    obj.insert(u"project_type"_s, u"mod"_s);
    return QJsonDocument(obj).toJson(QJsonDocument::Compact);
}

QByteArray versionJsonArray(const QString& project_id,
                            const QString& version_id,
                            const QString& version_num,
                            const QString& filename, const QString& url,
                            const QString& sha512)
{
    QJsonObject hashes;
    hashes.insert(u"sha512"_s, sha512);
    QJsonObject file;
    file.insert(u"url"_s, url);
    file.insert(u"filename"_s, filename);
    file.insert(u"primary"_s, true);
    file.insert(u"hashes"_s, hashes);

    QJsonObject ver;
    ver.insert(u"id"_s, version_id);
    ver.insert(u"project_id"_s, project_id);
    ver.insert(u"name"_s, version_num);
    ver.insert(u"version_number"_s, version_num);
    ver.insert(u"version_type"_s, u"release"_s);
    ver.insert(u"date_published"_s, u"2026-01-01T00:00:00Z"_s);
    ver.insert(u"game_versions"_s, QJsonArray{u"1.21.1"_s});
    ver.insert(u"loaders"_s, QJsonArray{u"fabric"_s});
    ver.insert(u"files"_s, QJsonArray{file});
    ver.insert(u"dependencies"_s, QJsonArray{});
    return QJsonDocument(QJsonArray{ver}).toJson(QJsonDocument::Compact);
}

class MockModrinthHandler : public QObject
{
    Q_OBJECT
public:
    MockModrinthHandler(QTcpServer* server, quint16 port,
                        std::atomic<bool>* evil_downloaded,
                        QObject* parent = nullptr)
        : QObject(parent),
          m_server(server),
          m_port(port),
          m_evil_downloaded(evil_downloaded)
    {
        connect(m_server, &QTcpServer::newConnection, this,
                &MockModrinthHandler::onNewConnection);
    }

private Q_SLOTS:
    void onNewConnection()
    {
        while (QTcpSocket* sock = m_server->nextPendingConnection())
        {
            connect(sock, &QTcpSocket::readyRead, this,
                    &MockModrinthHandler::onSocketReadyRead);
            connect(sock, &QTcpSocket::disconnected, sock,
                    &QObject::deleteLater);
        }
    }

    void onSocketReadyRead()
    {
        auto* sock = qobject_cast<QTcpSocket*>(sender());
        if (!sock)
        {
            return;
        }
        QByteArray& data = m_buffers[sock];
        data.append(sock->readAll());
        const qsizetype header_end = data.indexOf("\r\n\r\n");
        if (header_end < 0)
        {
            return;
        }
        qint64 content_length = 0;
        const QList<QByteArray> header_lines = data.left(header_end).split('\n');
        for (const QByteArray& raw_line : header_lines)
        {
            const QByteArray line = raw_line.trimmed();
            if (line.startsWith("Content-Length:") ||
                line.startsWith("content-length:"))
            {
                bool ok = false;
                const qint64 parsed = line.mid(15).trimmed().toLongLong(&ok);
                if (ok && parsed >= 0)
                {
                    content_length = parsed;
                }
            }
        }
        const qint64 header_end_i64 = header_end;
        const qint64 data_size_i64 = data.size();
        if (data_size_i64 < header_end_i64 + 4 + content_length)
        {
            return;
        }
        const QByteArray full_request = m_buffers.take(sock);
        const qsizetype line_end = full_request.indexOf("\r\n");
        if (line_end <= 0)
        {
            return;
        }
        const QList<QByteArray> parts = full_request.left(line_end).split(' ');
        if (parts.size() < 2)
        {
            return;
        }
        const QString target = QString::fromLatin1(parts[1]);
        const QString path = target.section(u'?', 0, 0);
        const QByteArray body = full_request.mid(header_end + 4);
        const QString base_url =
            u"http://127.0.0.1:%1"_s.arg(QString::number(m_port));

        const QString good_sha512 = sha512Hex("GOOD-JAR-BYTES"_ba);
        const QString evil_sha512 = sha512Hex("EVIL-JAR-BYTES"_ba);
        const QString gone_sha512 = sha512Hex("GONE-JAR-BYTES"_ba);

        QByteArray resp;
        if (path == "/v2/project/evil"_L1)
        {
            resp = httpResponse("200 OK", "application/json",
                                projectJson(u"EVIL1"_s, u"evil"_s, u"Evil"_s));
        }
        else if (path == "/v2/project/EVIL1/version"_L1)
        {
            resp = httpResponse(
                "200 OK", "application/json",
                versionJsonArray(u"EVIL1"_s, u"v-evil"_s, u"1.0.0"_s,
                                 u"../escape.jar"_s,
                                 base_url + u"/files/evil.jar"_s, evil_sha512));
        }
        else if (path == "/v2/project/good"_L1)
        {
            resp = httpResponse("200 OK", "application/json",
                                projectJson(u"GOOD1"_s, u"good"_s, u"Good"_s));
        }
        else if (path == "/v2/project/GOOD1/version"_L1)
        {
            resp = httpResponse(
                "200 OK", "application/json",
                versionJsonArray(u"GOOD1"_s, u"v-good"_s, u"1.0.0"_s,
                                 u"good.jar"_s,
                                 base_url + u"/files/good.jar"_s, good_sha512));
        }
        else if (path == "/v2/project/gone"_L1)
        {
            resp = httpResponse("200 OK", "application/json",
                                projectJson(u"GONE1"_s, u"gone"_s, u"Gone"_s));
        }
        else if (path == "/v2/project/GONE1/version"_L1)
        {
            resp = httpResponse(
                "200 OK", "application/json",
                versionJsonArray(u"GONE1"_s, u"v-gone"_s, u"1.0.0"_s,
                                 u"gone.jar"_s,
                                 base_url + u"/files/gone.jar"_s, gone_sha512));
        }
        else if (path == "/v2/project/PREREL"_L1)
        {
            resp = httpResponse(
                "200 OK", "application/json",
                projectJson(u"PREREL"_s, u"prerel"_s, u"PreRelDep"_s));
        }
        else if (path == "/v2/project/PREREL/version"_L1)
        {
            QJsonObject hashes;
            hashes.insert(u"sha512"_s, good_sha512);
            QJsonObject file;
            file.insert(u"url"_s, QString(base_url + u"/files/good.jar"_s));
            file.insert(u"filename"_s, u"prerel-dep.jar"_s);
            file.insert(u"primary"_s, true);
            file.insert(u"hashes"_s, hashes);

            QJsonObject ver;
            ver.insert(u"id"_s, u"v-prerel"_s);
            ver.insert(u"project_id"_s, u"PREREL"_s);
            ver.insert(u"name"_s, u"1.0.0"_s);
            ver.insert(u"version_number"_s, u"1.0.0"_s);
            ver.insert(u"version_type"_s, u"release"_s);
            ver.insert(u"date_published"_s, u"2026-01-01T00:00:00Z"_s);
            ver.insert(u"game_versions"_s, QJsonArray{u"1.21-pre2"_s});
            ver.insert(u"loaders"_s, QJsonArray{u"fabric"_s});
            ver.insert(u"files"_s, QJsonArray{file});
            ver.insert(u"dependencies"_s, QJsonArray{});
            resp = httpResponse(
                "200 OK", "application/json",
                QJsonDocument(QJsonArray{ver}).toJson(QJsonDocument::Compact));
        }
        else if (path == "/v2/version_files/update"_L1)
        {
            const QJsonObject req_body = QJsonDocument::fromJson(body).object();
            const QJsonArray hashes = req_body.value("hashes"_L1).toArray();
            QJsonObject resp_obj;
            for (const QJsonValue& h : hashes)
            {
                const QString hash = h.toString();
                QJsonObject ver;
                if (hash == "hash-good-old"_L1)
                {
                    ver = QJsonDocument::fromJson(
                              versionJsonArray(
                                  u"GOOD1"_s, u"v-good-2"_s, u"2.0.0"_s,
                                  u"good-2.0.jar"_s,
                                  base_url + u"/files/good.jar"_s, good_sha512))
                              .array()
                              .at(0)
                              .toObject();
                }
                else if (hash == "hash-gone-old"_L1)
                {
                    ver = QJsonDocument::fromJson(
                              versionJsonArray(
                                  u"GONE1"_s, u"v-gone-2"_s, u"2.0.0"_s,
                                  u"gone-2.0.jar"_s,
                                  base_url + u"/files/gone.jar"_s, gone_sha512))
                              .array()
                              .at(0)
                              .toObject();
                }
                else if (hash == "hash-evil-old"_L1)
                {
                    ver = QJsonDocument::fromJson(
                              versionJsonArray(
                                  u"EVIL1"_s, u"v-evil-2"_s, u"2.0.0"_s,
                                  u"../escape.jar"_s,
                                  base_url + u"/files/evil.jar"_s, evil_sha512))
                              .array()
                              .at(0)
                              .toObject();
                }
                else if (hash == "hash-withdep-old"_L1)
                {
                    ver = QJsonDocument::fromJson(
                              versionJsonArray(
                                  u"GOOD1"_s, u"v-good-2"_s, u"2.0.0"_s,
                                  u"good-2.0.jar"_s,
                                  base_url + u"/files/good.jar"_s, good_sha512))
                              .array()
                              .at(0)
                              .toObject();
                    QJsonArray deps;
                    QJsonObject dep;
                    dep.insert("project_id"_L1, u"SLOWDEP"_s);
                    dep.insert("dependency_type"_L1, u"required"_s);
                    deps.append(dep);
                    ver.insert("dependencies"_L1, deps);
                }
                if (!ver.isEmpty())
                {
                    resp_obj.insert(hash, ver);
                }
            }
            resp = httpResponse(
                "200 OK", "application/json",
                QJsonDocument(resp_obj).toJson(QJsonDocument::Compact));
        }
        else if (path == "/v2/project/SLOWDEP"_L1)
        {
            // Hold the request open until the client skips/aborts it.
            return;
        }
        else if (path == "/files/good.jar"_L1)
        {
            resp = httpResponse("200 OK", "application/octet-stream",
                                "GOOD-JAR-BYTES");
        }
        else if (path == "/files/evil.jar"_L1)
        {
            m_evil_downloaded->store(true);
            resp = httpResponse("200 OK", "application/octet-stream",
                                "EVIL-JAR-BYTES");
        }
        else
        {
            resp = httpResponse("404 Not Found", "text/plain", "not found");
        }

        sock->write(resp);
        sock->flush();
        sock->disconnectFromHost();
    }

private:
    QTcpServer* m_server = nullptr;
    quint16 m_port = 0;
    std::atomic<bool>* m_evil_downloaded = nullptr;
    QHash<QTcpSocket*, QByteArray> m_buffers;
};

class MockModrinthServerThread : public QThread
{
public:
    ~MockModrinthServerThread() override
    {
        quit();
        wait();
    }

    quint16 startAndWaitPort()
    {
        start();
        QMutexLocker lock(&m_mutex);
        while (!m_ready)
        {
            m_cond.wait(&m_mutex);
        }
        return m_port;
    }

    bool evilDownloaded() const noexcept
    {
        return m_evil_downloaded.load();
    }

protected:
    void run() override
    {
        QTcpServer server;
        const bool ok = server.listen(QHostAddress::LocalHost, 0);
        {
            QMutexLocker lock(&m_mutex);
            m_port = ok ? server.serverPort() : 0;
            m_ready = true;
            m_cond.wakeAll();
        }
        if (!ok)
        {
            return;
        }
        MockModrinthHandler handler(&server, m_port, &m_evil_downloaded);
        QEventLoop loop;
        connect(this, &QThread::finished, &loop, &QEventLoop::quit);
        exec();
    }

private:
    QMutex m_mutex;
    QWaitCondition m_cond;
    bool m_ready = false;
    quint16 m_port = 0;
    std::atomic<bool> m_evil_downloaded{false};
};

bool setupMockDataDir(const QString& data_dir, quint16 port)
{
    const QString inst_root = FS::pathCombine(data_dir, u"instances"_s, u"demo"_s);
    if (!QDir().mkpath(FS::pathCombine(inst_root, u".minecraft"_s, u"mods"_s)))
    {
        return false;
    }

    QJsonArray sources;
    QJsonObject mock_src;
    mock_src.insert(u"name"_s, u"mock"_s);
    mock_src.insert(u"api_url"_s,
                    u"http://127.0.0.1:%1/v2"_s.arg(QString::number(port)));
    sources.append(mock_src);
    const QString sources_json =
        QString::fromUtf8(QJsonDocument(sources).toJson(QJsonDocument::Compact));

    const QString cfg =
        u"[General]\nLanguage=en_US\nFlameKeyShouldBeFetchedOnStartup=false\n"
        "ModrinthSources=%1\n"_s.arg(sources_json);
    if (!FS::write(FS::pathCombine(data_dir, u"polymc.cfg"_s), cfg.toUtf8()))
    {
        return false;
    }

    if (!FS::write(FS::pathCombine(inst_root, u"instance.cfg"_s),
                   QByteArray("InstanceType=OneSix\nname=Demo\n")))
    {
        return false;
    }

    const QByteArray pack(
        "{\"formatVersion\":1,\"components\":["
        "{\"uid\":\"net.minecraft\",\"version\":\"1.21.1\"},"
        "{\"uid\":\"net.fabricmc.fabric-loader\",\"version\":\"0.16.5\"}]}");
    return bool(FS::write(FS::pathCombine(inst_root, u"mmc-pack.json"_s), pack));
}

int runCliApp(const QStringList& args, QByteArray& stdout_out,
              QByteArray* stderr_out = nullptr)
{
    const QString saved_cwd = QDir::currentPath();
    FdCapture cap_out(stdout);
    FdCapture cap_err(stderr);
    if (!cap_out.start() || (stderr_out && !cap_err.start()))
    {
        return -1;
    }
    ArgvBuilder argv(args);
    int code = -1;
    {
        Application app(argv.m_argc, argv.m_ptrs.data());
        if (app.status() == Application::StartingUp ||
            app.status() == Application::Initialized)
        {
            QMetaObject::invokeMethod(&app, &Application::start,
                                      Qt::QueuedConnection);
            const int exec_code = app.exec();
            code = exec_code != 0 ? exec_code : app.exitCode();
        }
        else
        {
            code = app.exitCode();
        }
    }
    stdout_out = cap_out.finish();
    if (stderr_out)
    {
        *stderr_out = cap_err.finish();
    }
    QDir::setCurrent(saved_cwd);
    return code;
}

bool test_rejectedFilenameExits1BeforeDownloading(quint16 port,
                                                  const MockModrinthServerThread& server)
{
    QTemporaryDir tmp;
    if (!tmp.isValid() || !setupMockDataDir(tmp.path(), port))
    {
        std::fprintf(stderr, "FAIL: setupMockDataDir failed\n");
        return false;
    }

    QByteArray out;
    const int rc = runCliApp(
        {u"polymc"_s, u"-d"_s, tmp.path(), u"--json"_s, u"mod"_s, u"add"_s,
         u"demo"_s, u"--source"_s, u"mock"_s, u"--no-deps"_s, u"evil"_s},
        out);

    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(out.trimmed(), &err);
    if (rc != 1 || err.error != QJsonParseError::NoError ||
        server.evilDownloaded())
    {
        std::fprintf(stderr,
                     "FAIL [rejectedFilenameExits1BeforeDownloading]: rc=%d "
                     "evilDownloaded=%d jsonErr=%s stdout=%s\n",
                     rc, server.evilDownloaded() ? 1 : 0,
                     qPrintable(err.errorString()), out.constData());
        return false;
    }

    if (QFileInfo::exists(FS::pathCombine(
            tmp.path(), u"instances/demo/.minecraft"_s, u"escape.jar"_s)))
    {
        std::fprintf(stderr,
                     "FAIL [rejectedFilenameExits1BeforeDownloading]: escaped "
                     "file exists\n");
        return false;
    }

    std::fprintf(stderr, "PASS [rejectedFilenameExits1BeforeDownloading]\n");
    return true;
}

bool test_partialDownloadFailureReportsInstalledAndFailed(quint16 port)
{
    QTemporaryDir tmp;
    if (!tmp.isValid() || !setupMockDataDir(tmp.path(), port))
    {
        std::fprintf(stderr, "FAIL: setupMockDataDir failed\n");
        return false;
    }

    QByteArray out;
    const int rc = runCliApp(
        {u"polymc"_s, u"-d"_s, tmp.path(), u"--json"_s, u"mod"_s, u"add"_s,
         u"demo"_s, u"--source"_s, u"mock"_s, u"--no-deps"_s, u"good"_s,
         u"gone"_s},
        out);

    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(out.trimmed(), &err);
    if (rc != 4 || err.error != QJsonParseError::NoError || !doc.isObject())
    {
        std::fprintf(stderr,
                     "FAIL [partialDownloadFailureReportsInstalledAndFailed]: "
                     "rc=%d jsonErr=%s stdout=%s\n",
                     rc, qPrintable(err.errorString()), out.constData());
        return false;
    }

    const QString good_jar = FS::pathCombine(
        tmp.path(), u"instances/demo/.minecraft/mods"_s, u"good.jar"_s);
    if (!QFileInfo::exists(good_jar))
    {
        std::fprintf(stderr,
                     "FAIL [partialDownloadFailureReportsInstalledAndFailed]: "
                     "good.jar was not installed\n");
        return false;
    }

    const QJsonObject details = doc.object()
                                    .value("error"_L1)
                                    .toObject()
                                    .value("details"_L1)
                                    .toObject();
    const QJsonArray installed = details.value("installed"_L1).toArray();
    const QJsonArray failed = details.value("failed"_L1).toArray();
    const QString fail_reason =
        failed.isEmpty() ? QString()
                         : failed.at(0).toObject().value("reason"_L1).toString();
    if (installed.size() != 1 ||
        installed.at(0).toObject().value("filename"_L1).toString() !=
            "good.jar"_L1 ||
        failed.size() != 1 ||
        failed.at(0).toObject().value("filename"_L1).toString() !=
            "gone.jar"_L1 ||
        !fail_reason.contains("gone.jar"_L1) ||
        fail_reason.contains("One of the tasks failed"_L1))
    {
        std::fprintf(stderr,
                     "FAIL [partialDownloadFailureReportsInstalledAndFailed]: "
                     "expected installed=[good.jar] and failed=[gone.jar] with "
                     "URL reason, stdout=%s\n",
                     out.constData());
        return false;
    }

    // Plain output must name both installed and failed files plus real reason
    {
        QTemporaryDir text_tmp;
        if (!text_tmp.isValid() || !setupMockDataDir(text_tmp.path(), port))
        {
            return false;
        }
        QByteArray text_out;
        QByteArray text_err;
        const int text_rc = runCliApp(
            {u"polymc"_s, u"-d"_s, text_tmp.path(), u"mod"_s, u"add"_s,
             u"demo"_s, u"--source"_s, u"mock"_s, u"--no-deps"_s, u"good"_s,
             u"gone"_s},
            text_out, &text_err);
        const QString err_str = QString::fromUtf8(text_err);
        if (text_rc != 4 ||
            !err_str.contains("Installed before failure: good.jar"_L1) ||
            !err_str.contains("Failed: gone.jar"_L1) ||
            err_str.contains("One of the tasks failed"_L1))
        {
            std::fprintf(stderr,
                         "FAIL [partialDownloadFailure text]: rc=%d stderr=%s\n",
                         text_rc, text_err.constData());
            return false;
        }
    }

    std::fprintf(stderr,
                 "PASS [partialDownloadFailureReportsInstalledAndFailed]\n");
    return true;
}

bool writeIndexedMockMod(const QString& mods_dir, quint16 port,
                         const QString& filename, const QString& slug,
                         const QString& project_id, const QString& hash)
{
    const QString index_dir = FS::pathCombine(mods_dir, u".index"_s);
    if (!QDir().mkpath(index_dir))
    {
        return false;
    }
    if (!FS::write(FS::pathCombine(mods_dir, filename), QByteArray("old")))
    {
        return false;
    }
    const QString toml = u"name = '%1'\n"
                         "filename = '%2'\n"
                         "side = 'both'\n"
                         "[download]\n"
                         "mode = 'url'\n"
                         "url = 'http://127.0.0.1:%3/files/%2'\n"
                         "hash-format = 'sha512'\n"
                         "hash = '%4'\n"
                         "[update.modrinth]\n"
                         "mod-id = '%5'\n"
                         "version = 'v1'\n"
                         "api-url = 'http://127.0.0.1:%3/v2'\n"_s.arg(
                             slug, filename, QString::number(port), hash,
                             project_id);
    return bool(FS::write(FS::pathCombine(index_dir, slug + u".pw.toml"_s),
                          toml.toUtf8()));
}

bool test_updatePartialFailureAndRejectedFilename(
    quint16 port, const MockModrinthServerThread& server)
{
    // 1. Partial download failure in mod update reports both installed & failed
    {
        QTemporaryDir tmp;
        if (!tmp.isValid() || !setupMockDataDir(tmp.path(), port))
        {
            return false;
        }
        const QString mods_dir = FS::pathCombine(
            tmp.path(), u"instances/demo/.minecraft"_s, u"mods"_s);
        if (!writeIndexedMockMod(mods_dir, port, u"good-1.0.jar"_s, u"good"_s,
                                 u"GOOD1"_s, u"hash-good-old"_s) ||
            !writeIndexedMockMod(mods_dir, port, u"gone-1.0.jar"_s, u"gone"_s,
                                 u"GONE1"_s, u"hash-gone-old"_s))
        {
            return false;
        }

        QByteArray out;
        const int rc = runCliApp(
            {u"polymc"_s, u"-d"_s, tmp.path(), u"--json"_s, u"mod"_s,
             u"update"_s, u"demo"_s, u"--no-deps"_s},
            out);

        QJsonParseError err{};
        const QJsonDocument doc = QJsonDocument::fromJson(out.trimmed(), &err);
        const QJsonObject details = doc.object()
                                        .value("error"_L1)
                                        .toObject()
                                        .value("details"_L1)
                                        .toObject();
        const QJsonArray installed = details.value("installed"_L1).toArray();
        const QJsonArray failed = details.value("failed"_L1).toArray();
        const QString fail_reason =
            failed.isEmpty()
                ? QString()
                : failed.at(0).toObject().value("reason"_L1).toString();
        if (rc != 4 || err.error != QJsonParseError::NoError ||
            installed.size() != 1 ||
            installed.at(0).toObject().value("filename"_L1).toString() !=
                "good-2.0.jar"_L1 ||
            failed.size() != 1 ||
            failed.at(0).toObject().value("filename"_L1).toString() !=
                "gone-2.0.jar"_L1 ||
            !fail_reason.contains("gone.jar"_L1) ||
            fail_reason.contains("One of the tasks failed"_L1))
        {
            std::fprintf(stderr,
                         "FAIL [updatePartialFailure]: rc=%d stdout=%s\n", rc,
                         out.constData());
            return false;
        }
    }

    // 1b. Plain output of partial update failure names failed file and reason
    {
        QTemporaryDir tmp;
        if (!tmp.isValid() || !setupMockDataDir(tmp.path(), port))
        {
            return false;
        }
        const QString mods_dir = FS::pathCombine(
            tmp.path(), u"instances/demo/.minecraft"_s, u"mods"_s);
        if (!writeIndexedMockMod(mods_dir, port, u"good-1.0.jar"_s, u"good"_s,
                                 u"GOOD1"_s, u"hash-good-old"_s) ||
            !writeIndexedMockMod(mods_dir, port, u"gone-1.0.jar"_s, u"gone"_s,
                                 u"GONE1"_s, u"hash-gone-old"_s))
        {
            return false;
        }
        QByteArray out;
        QByteArray err_bytes;
        const int rc = runCliApp(
            {u"polymc"_s, u"-d"_s, tmp.path(), u"mod"_s, u"update"_s,
             u"demo"_s},
            out, &err_bytes);
        const QString err_str = QString::fromUtf8(err_bytes);
        if (rc != 4 ||
            !err_str.contains("Installed before failure: good-2.0.jar"_L1) ||
            !err_str.contains("Failed: gone-2.0.jar"_L1) ||
            err_str.contains("One of the tasks failed"_L1))
        {
            std::fprintf(stderr,
                         "FAIL [updatePartialFailure text]: rc=%d stderr=%s\n",
                         rc, err_bytes.constData());
            return false;
        }
    }

    // 2. Rejected update filename exits 1 before downloading
    {
        QTemporaryDir tmp;
        if (!tmp.isValid() || !setupMockDataDir(tmp.path(), port))
        {
            return false;
        }
        const QString mods_dir = FS::pathCombine(
            tmp.path(), u"instances/demo/.minecraft"_s, u"mods"_s);
        if (!writeIndexedMockMod(mods_dir, port, u"evil-1.0.jar"_s, u"evil"_s,
                                 u"EVIL1"_s, u"hash-evil-old"_s))
        {
            return false;
        }

        QByteArray out;
        const int rc = runCliApp(
            {u"polymc"_s, u"-d"_s, tmp.path(), u"--json"_s, u"mod"_s,
             u"update"_s, u"demo"_s, u"--no-deps"_s},
            out);
        if (rc != 1 || server.evilDownloaded())
        {
            std::fprintf(stderr,
                         "FAIL [updateRejectedFilename]: rc=%d "
                         "evilDownloaded=%d stdout=%s\n",
                         rc, server.evilDownloaded() ? 1 : 0, out.constData());
            return false;
        }
    }

    std::fprintf(stderr, "PASS [updatePartialFailureAndRejectedFilename]\n");
    return true;
}

class StepStatusProbeCommand final : public Cli::Command
{
    Q_OBJECT
public:
    explicit StepStatusProbeCommand(QString mods_dir, bool* ok, QString* err)
        : m_mods_dir(std::move(mods_dir)), m_ok(ok), m_error(err)
    {
    }

    QString group() const override
    {
        return u"probe-update"_s;
    }
    QString summary() const override
    {
        return u"Test probe"_s;
    }
    bool changesData() const noexcept override
    {
        return false;
    }

    void start(const Cli::Context& context) override
    {
        m_inst = context.m_app->instances()->getInstanceById(u"demo"_s);
        if (!m_inst)
        {
            *m_error = u"missing demo instance"_s;
            finish(Cli::ExitCode::GeneralFailure);
            return;
        }
        if (auto* profile = m_inst->getPackProfile())
        {
            (void)profile->ensureLoaded();
        }
        m_model = std::make_unique<ResourceFolderModel>(
            QDir(m_mods_dir), ResourceFolderModel::Kind::Mod, true);
        connect(m_model.get(), &ResourceFolderModel::updateFinished, this,
                &StepStatusProbeCommand::onLoaded);
        m_model->update();
    }

private Q_SLOTS:
    void onLoaded()
    {
        disconnect(m_model.get(), &ResourceFolderModel::updateFinished, this,
                   &StepStatusProbeCommand::onLoaded);

        ContentUpdateCheckTask::Options opts;
        opts.type = ModPlatform::Mod;
        opts.resolve_dependencies = false;

        m_task = makeUniqueQObjectPtr<ContentUpdateCheckTask>(
            m_inst.get(), m_model.get(), m_model->allResources(), opts);
        if (m_task->isMultiStep())
        {
            *m_error = u"single provider reported multi-step"_s;
            finish(Cli::ExitCode::GeneralFailure);
            return;
        }
        connect(m_task.get(), &Task::stepStatus, this,
                &StepStatusProbeCommand::onStepStatus);
        connect(m_task.get(), &Task::status, this,
                &StepStatusProbeCommand::onStepStatus);
        connect(m_task.get(), &Task::finished, this,
                &StepStatusProbeCommand::onCheckFinished);
        m_task->start();
    }

    void onStepStatus()
    {
        if (m_task)
        {
            const QString s = m_task->getStepStatus();
            if (!s.isEmpty() && !m_statuses.contains(s))
            {
                m_statuses.append(s);
            }
        }
    }

    void onCheckFinished()
    {
        bool saw_waiting = false;
        for (const QString& s : m_statuses)
        {
            if (s.contains("Waiting for API response"_L1))
            {
                saw_waiting = true;
                break;
            }
        }
        if (!m_task->wasSuccessful() || !saw_waiting)
        {
            *m_error = u"ok=%1 statuses=[%2]"_s.arg(
                m_task->wasSuccessful() ? u"1"_s : u"0"_s,
                m_statuses.join(u" | "_s));
            finish(Cli::ExitCode::GeneralFailure);
            return;
        }

        // Add a CurseForge mod and check dual-provider isMultiStep()
        if (!FS::write(FS::pathCombine(m_mods_dir, u"cf-1.0.jar"_s),
                       QByteArray("cf")) ||
            !FS::write(
                FS::pathCombine(m_mods_dir, u".index/cf.pw.toml"_s),
                QByteArray(
                    "name = 'CF'\nfilename = 'cf-1.0.jar'\nside = 'both'\n"
                    "[download]\nmode = 'url'\nurl = 'https://example.invalid/cf.jar'\n"
                    "hash-format = 'sha1'\nhash = 'deadbeef'\n"
                    "[update.curseforge]\nfile-id = 1\nproject-id = 2\n")))
        {
            *m_error = u"failed writing cf fixture"_s;
            finish(Cli::ExitCode::GeneralFailure);
            return;
        }
        connect(m_model.get(), &ResourceFolderModel::updateFinished, this,
                &StepStatusProbeCommand::onDualLoaded);
        m_model->update();
    }

    void onDualLoaded()
    {
        disconnect(m_model.get(), &ResourceFolderModel::updateFinished, this,
                   &StepStatusProbeCommand::onDualLoaded);
        ContentUpdateCheckTask::Options opts;
        opts.type = ModPlatform::Mod;
        opts.resolve_dependencies = false;
        ContentUpdateCheckTask dual_task(m_inst.get(), m_model.get(),
                                         m_model->allResources(), opts);
        if (!dual_task.isMultiStep())
        {
            *m_error = u"dual providers did not report multi-step"_s;
            finish(Cli::ExitCode::GeneralFailure);
            return;
        }
        *m_ok = true;
        finish(Cli::ExitCode::Success);
    }

private:
    QString m_mods_dir;
    bool* m_ok = nullptr;
    QString* m_error = nullptr;
    InstancePtr m_inst;
    std::unique_ptr<ResourceFolderModel> m_model;
    unique_qobject_ptr<ContentUpdateCheckTask> m_task;
    QStringList m_statuses;
};

bool test_contentUpdateCheckTaskStepStatusAndMultiStep(quint16 port)
{
    QTemporaryDir tmp;
    if (!tmp.isValid() || !setupMockDataDir(tmp.path(), port))
    {
        return false;
    }
    const QString cfg_path = FS::pathCombine(tmp.path(), u"polymc.cfg"_s);
    const auto cfg_bytes = FS::read(cfg_path);
    if (!cfg_bytes)
    {
        return false;
    }
    QByteArray updated_cfg = cfg_bytes.value();
    updated_cfg.append("FlameKeyOverride=dummy\n");
    if (!FS::write(cfg_path, updated_cfg))
    {
        return false;
    }

    const QString mods_dir =
        FS::pathCombine(tmp.path(), u"instances/demo/.minecraft"_s, u"mods"_s);
    if (!writeIndexedMockMod(mods_dir, port, u"good-1.0.jar"_s, u"good"_s,
                             u"GOOD1"_s, u"hash-good-old"_s))
    {
        return false;
    }

    bool ok = false;
    QString err;
    auto registry = std::make_unique<Cli::Registry>();
    registry->addGroup(u"probe-update"_s, u"probe"_s);
    registry->add(
        std::make_unique<StepStatusProbeCommand>(mods_dir, &ok, &err));

    const QString saved_cwd = QDir::currentPath();
    ArgvBuilder argv({u"polymc"_s, u"-d"_s, tmp.path(), u"probe-update"_s});
    int rc = -1;
    {
        Application app(argv.m_argc, argv.m_ptrs.data(), std::move(registry));
        if (app.status() == Application::StartingUp ||
            app.status() == Application::Initialized)
        {
            QMetaObject::invokeMethod(&app, &Application::start,
                                      Qt::QueuedConnection);
            const int exec_code = app.exec();
            rc = exec_code != 0 ? exec_code : app.exitCode();
        }
        else
        {
            rc = app.exitCode();
        }
    }
    QDir::setCurrent(saved_cwd);

    if (rc != 0 || !ok)
    {
        std::fprintf(stderr, "FAIL [stepStatus]: rc=%d err=%s\n", rc,
                     err.toUtf8().constData());
        return false;
    }
    std::fprintf(stderr, "PASS [contentUpdateCheckTaskStepStatusAndMultiStep]\n");
    return true;
}

class SkipDependencyProbeCommand final : public Cli::Command
{
    Q_OBJECT
public:
    explicit SkipDependencyProbeCommand(QString mods_dir, bool* ok,
                                        QString* err)
        : m_mods_dir(std::move(mods_dir)), m_ok(ok), m_error(err)
    {
    }

    QString group() const override
    {
        return u"probe-skip-dep"_s;
    }
    QString summary() const override
    {
        return u"Test dependency skip"_s;
    }
    bool changesData() const noexcept override
    {
        return false;
    }

    void start(const Cli::Context& context) override
    {
        m_inst = context.m_app->instances()->getInstanceById(u"demo"_s);
        if (!m_inst)
        {
            *m_error = u"missing demo instance"_s;
            finish(Cli::ExitCode::GeneralFailure);
            return;
        }
        if (auto* profile = m_inst->getPackProfile())
        {
            (void)profile->ensureLoaded();
        }
        m_model = std::make_unique<ResourceFolderModel>(
            QDir(m_mods_dir), ResourceFolderModel::Kind::Mod, true);
        connect(m_model.get(), &ResourceFolderModel::updateFinished, this,
                &SkipDependencyProbeCommand::onLoaded);
        m_model->update();
    }

private Q_SLOTS:
    void onLoaded()
    {
        disconnect(m_model.get(), &ResourceFolderModel::updateFinished, this,
                   &SkipDependencyProbeCommand::onLoaded);

        m_poll_timer.setInterval(20);
        connect(&m_poll_timer, &QTimer::timeout, this,
                &SkipDependencyProbeCommand::onPollModal);
        m_poll_timer.start();

        QList<Resource*> candidates = m_model->allResources();
        ModUpdateDialog dialog(nullptr, ModPlatform::Mod, m_inst.get(),
                               m_model.get(), candidates);
        dialog.checkCandidates();
        m_poll_timer.stop();

        const auto status = dialog.status();
        const auto tasks = dialog.getTasks();
        if (m_button_text != "Skip"_L1 ||
            status != ModUpdateDialog::CheckStatus::UpdatesAvailable ||
            tasks.size() != 1)
        {
            *m_error = u"button='%1' status=%2 tasks=%3"_s.arg(
                m_button_text, QString::number(static_cast<int>(status)),
                QString::number(tasks.size()));
            finish(Cli::ExitCode::GeneralFailure);
            return;
        }
        *m_ok = true;
        finish(Cli::ExitCode::Success);
    }

    void onPollModal()
    {
        QWidget* modal = QApplication::activeModalWidget();
        if (!modal)
        {
            return;
        }
        auto* label = modal->findChild<QLabel*>(u"statusLabel"_s);
        auto* btn = modal->findChild<QPushButton*>(u"skipButton"_s);
        if (label && btn && btn->isVisible() && btn->isEnabled() &&
            label->text().contains("dependencies"_L1, Qt::CaseInsensitive))
        {
            m_button_text = btn->text();
            m_poll_timer.stop();
            btn->click();
        }
    }

private:
    QString m_mods_dir;
    bool* m_ok = nullptr;
    QString* m_error = nullptr;
    InstancePtr m_inst;
    std::unique_ptr<ResourceFolderModel> m_model;
    QTimer m_poll_timer;
    QString m_button_text;
};

bool test_modUpdateDialogSkipDependenciesKeepsUpdates(quint16 port)
{
    QTemporaryDir tmp;
    if (!tmp.isValid() || !setupMockDataDir(tmp.path(), port))
    {
        return false;
    }
    const QString mods_dir =
        FS::pathCombine(tmp.path(), u"instances/demo/.minecraft"_s, u"mods"_s);
    if (!writeIndexedMockMod(mods_dir, port, u"good-1.0.jar"_s, u"good"_s,
                             u"GOOD1"_s, u"hash-withdep-old"_s))
    {
        return false;
    }

    bool ok = false;
    QString err;
    auto registry = std::make_unique<Cli::Registry>();
    registry->addGroup(u"probe-skip-dep"_s, u"probe"_s);
    registry->add(
        std::make_unique<SkipDependencyProbeCommand>(mods_dir, &ok, &err));

    const QString saved_cwd = QDir::currentPath();
    ArgvBuilder argv({u"polymc"_s, u"-d"_s, tmp.path(), u"probe-skip-dep"_s});
    int rc = -1;
    {
        Application app(argv.m_argc, argv.m_ptrs.data(), std::move(registry));
        if (app.status() == Application::StartingUp ||
            app.status() == Application::Initialized)
        {
            QMetaObject::invokeMethod(&app, &Application::start,
                                      Qt::QueuedConnection);
            const int exec_code = app.exec();
            rc = exec_code != 0 ? exec_code : app.exitCode();
        }
        else
        {
            rc = app.exitCode();
        }
    }
    QDir::setCurrent(saved_cwd);

    if (rc != 0 || !ok)
    {
        std::fprintf(stderr, "FAIL [skipDeps]: rc=%d err=%s\n", rc,
                     err.toUtf8().constData());
        return false;
    }
    std::fprintf(stderr, "PASS [modUpdateDialogSkipDependenciesKeepsUpdates]\n");
    return true;
}

bool test_updateFailsWhenNothingChecked(quint16 port)
{
    // 1. Unindexed mod + --metadata-provider where lookup fails for every file
    {
        QTemporaryDir tmp;
        if (!tmp.isValid() || !setupMockDataDir(tmp.path(), port))
        {
            return false;
        }
        const QString mods_dir = FS::pathCombine(
            tmp.path(), u"instances/demo/.minecraft"_s, u"mods"_s);
        if (!QDir().mkpath(mods_dir) ||
            !FS::write(FS::pathCombine(mods_dir, u"unknown.jar"_s),
                       QByteArray("not-on-modrinth")))
        {
            return false;
        }

        // Plain output must fail and must not say "up to date"
        QByteArray text_out;
        const int text_rc = runCliApp(
            {u"polymc"_s, u"-d"_s, tmp.path(), u"mod"_s, u"update"_s,
             u"demo"_s, u"--metadata-provider"_s, u"modrinth"_s,
             u"--metadata-source"_s, u"mock"_s},
            text_out);
        if (text_rc == 0 ||
            QString::fromUtf8(text_out).contains("up to date"_L1,
                                                 Qt::CaseInsensitive))
        {
            std::fprintf(stderr,
                         "FAIL [updateNothingChecked text]: rc=%d stdout=%s\n",
                         text_rc, text_out.constData());
            return false;
        }

        // JSON output must return an error with summary details
        QByteArray json_out;
        const int json_rc = runCliApp(
            {u"polymc"_s, u"-d"_s, tmp.path(), u"--json"_s, u"mod"_s,
             u"update"_s, u"demo"_s, u"--metadata-provider"_s, u"modrinth"_s,
             u"--metadata-source"_s, u"mock"_s},
            json_out);
        QJsonParseError err{};
        const QJsonDocument doc = QJsonDocument::fromJson(json_out, &err);
        const QJsonObject details = doc.object()
                                        .value("error"_L1)
                                        .toObject()
                                        .value("details"_L1)
                                        .toObject();
        if (json_rc == 0 || err.error != QJsonParseError::NoError ||
            !doc.object().contains("error"_L1) ||
            details.value("checkedCount"_L1).toInt(-1) != 0 ||
            details.value("failed"_L1).toArray().size() != 1)
        {
            std::fprintf(stderr,
                         "FAIL [updateNothingChecked json]: rc=%d stdout=%s\n",
                         json_rc, json_out.constData());
            return false;
        }
    }

    // 2. Empty folder must not claim "up to date"
    {
        QTemporaryDir tmp;
        if (!tmp.isValid() || !setupMockDataDir(tmp.path(), port))
        {
            return false;
        }
        QByteArray out;
        const int rc = runCliApp(
            {u"polymc"_s, u"-d"_s, tmp.path(), u"mod"_s, u"update"_s, u"demo"_s},
            out);
        if (rc != 0 ||
            QString::fromUtf8(out).contains("up to date"_L1,
                                            Qt::CaseInsensitive))
        {
            std::fprintf(stderr,
                         "FAIL [updateEmptyNotUpToDate]: rc=%d stdout=%s\n", rc,
                         out.constData());
            return false;
        }
    }

    std::fprintf(stderr, "PASS [updateFailsWhenNothingChecked]\n");
    return true;
}

class DepCompatProbeCommand final : public Cli::Command
{
    Q_OBJECT
public:
    explicit DepCompatProbeCommand(quint16 port, bool* ok, QString* err)
        : m_port(port), m_ok(ok), m_error(err)
    {
    }

    QString group() const override
    {
        return u"probe-dep-compat"_s;
    }
    QString summary() const override
    {
        return u"Test ResolveDependenciesTask compatibility"_s;
    }
    bool changesData() const noexcept override
    {
        return false;
    }

    void start(const Cli::Context& context) override
    {
        m_inst = context.m_app->instances()->getInstanceById(u"demo"_s);
        if (!m_inst)
        {
            *m_error = u"missing demo instance"_s;
            finish(Cli::ExitCode::GeneralFailure);
            return;
        }
        if (auto* profile = m_inst->getPackProfile())
        {
            (void)profile->ensureLoaded();
        }

        ModPlatform::IndexedPack root_pack;
        root_pack.addonId = u"ROOT1"_s;
        root_pack.slug = u"root"_s;
        root_pack.name = u"Root"_s;
        root_pack.provider = ModPlatform::Provider::MODRINTH;
        root_pack.apiUrl =
            u"http://127.0.0.1:%1/v2"_s.arg(QString::number(m_port));

        ModPlatform::IndexedVersion root_ver;
        root_ver.addonId = u"ROOT1"_s;
        root_ver.fileId = u"v1"_s;
        ModPlatform::Dependency dep;
        dep.addonId = u"PREREL"_s;
        dep.type = ModPlatform::DependencyType::Required;
        root_ver.dependencies.append(dep);

        // Unspecified loader + Modrinth pre-release MC version mapping
        // ("1.21 Pre-Release 2" -> "1.21-pre2") with a non-null Fabric instance
        m_task_prerel = makeUniqueQObjectPtr<ResolveDependenciesTask>(
            QList<ResolveDependenciesTask::Selected>{{root_pack, root_ver}},
            m_inst.get(), QList<Mod*>{});
        m_task_prerel->setTarget(u"1.21 Pre-Release 2"_s,
                                 ModPlatform::Unspecified);
        connect(m_task_prerel.get(), &Task::finished, this,
                &DepCompatProbeCommand::onPrerelFinished);
        m_task_prerel->start();
    }

private Q_SLOTS:
    void onPrerelFinished()
    {
        if (!m_task_prerel->wasSuccessful() ||
            m_task_prerel->resolved().size() != 1 ||
            !m_task_prerel->unresolved().isEmpty())
        {
            *m_error = u"prerel/unspecified failed: resolved=%1 unresolved=%2"_s
                           .arg(QString::number(m_task_prerel->resolved().size()),
                                QString::number(
                                    m_task_prerel->unresolved().size()));
            finish(Cli::ExitCode::GeneralFailure);
            return;
        }

        ModPlatform::IndexedPack root_pack;
        root_pack.addonId = u"ROOT2"_s;
        root_pack.slug = u"root2"_s;
        root_pack.name = u"Root2"_s;
        root_pack.provider = ModPlatform::Provider::MODRINTH;
        root_pack.apiUrl =
            u"http://127.0.0.1:%1/v2"_s.arg(QString::number(m_port));

        ModPlatform::IndexedVersion root_ver;
        root_ver.addonId = u"ROOT2"_s;
        root_ver.fileId = u"v1"_s;
        ModPlatform::Dependency dep;
        dep.addonId = u"PREREL"_s;
        dep.type = ModPlatform::DependencyType::Required;
        root_ver.dependencies.append(dep);

        // Empty mc_version + Unspecified loader with non-null instance must
        // also resolve cleanly (not fall back to instance's 1.21.1 / Fabric).
        m_task_empty = makeUniqueQObjectPtr<ResolveDependenciesTask>(
            QList<ResolveDependenciesTask::Selected>{{root_pack, root_ver}},
            m_inst.get(), QList<Mod*>{});
        m_task_empty->setTarget(QString(), ModPlatform::Unspecified);
        connect(m_task_empty.get(), &Task::finished, this,
                &DepCompatProbeCommand::onEmptyFinished);
        m_task_empty->start();
    }

    void onEmptyFinished()
    {
        if (!m_task_empty->wasSuccessful() ||
            m_task_empty->resolved().size() != 1 ||
            !m_task_empty->unresolved().isEmpty())
        {
            *m_error = u"empty mc_version failed: resolved=%1 unresolved=%2"_s
                           .arg(QString::number(m_task_empty->resolved().size()),
                                QString::number(
                                    m_task_empty->unresolved().size()));
            finish(Cli::ExitCode::GeneralFailure);
            return;
        }
        *m_ok = true;
        finish(Cli::ExitCode::Success);
    }

private:
    quint16 m_port = 0;
    bool* m_ok = nullptr;
    QString* m_error = nullptr;
    InstancePtr m_inst;
    unique_qobject_ptr<ResolveDependenciesTask> m_task_prerel;
    unique_qobject_ptr<ResolveDependenciesTask> m_task_empty;
};

bool test_resolveDependenciesUnspecifiedLoaderAndPrerelease(quint16 port)
{
    QTemporaryDir tmp;
    if (!tmp.isValid() || !setupMockDataDir(tmp.path(), port))
    {
        return false;
    }

    bool ok = false;
    QString err;
    auto registry = std::make_unique<Cli::Registry>();
    registry->addGroup(u"probe-dep-compat"_s, u"probe"_s);
    registry->add(
        std::make_unique<DepCompatProbeCommand>(port, &ok, &err));

    const QString saved_cwd = QDir::currentPath();
    ArgvBuilder argv(
        {u"polymc"_s, u"-d"_s, tmp.path(), u"probe-dep-compat"_s});
    int rc = -1;
    {
        Application app(argv.m_argc, argv.m_ptrs.data(), std::move(registry));
        if (app.status() == Application::StartingUp ||
            app.status() == Application::Initialized)
        {
            QMetaObject::invokeMethod(&app, &Application::start,
                                      Qt::QueuedConnection);
            const int exec_code = app.exec();
            rc = exec_code != 0 ? exec_code : app.exitCode();
        }
        else
        {
            rc = app.exitCode();
        }
    }
    QDir::setCurrent(saved_cwd);

    if (rc != 0 || !ok)
    {
        std::fprintf(stderr, "FAIL [depCompat]: rc=%d err=%s\n", rc,
                     err.toUtf8().constData());
        return false;
    }
    std::fprintf(stderr,
                 "PASS [resolveDependenciesUnspecifiedLoaderAndPrerelease]\n");
    return true;
}

}  // namespace

int main(int /*argc*/, char* /*argv*/[])
{
    qputenv("QT_QPA_PLATFORM", "offscreen");

    MockModrinthServerThread server;
    const quint16 port = server.startAndWaitPort();
    if (port == 0)
    {
        std::fprintf(stderr, "FAIL: could not start mock HTTP server\n");
        return 1;
    }

    int failures = 0;
    if (!test_rejectedFilenameExits1BeforeDownloading(port, server))
    {
        ++failures;
    }
    if (!test_partialDownloadFailureReportsInstalledAndFailed(port))
    {
        ++failures;
    }
    if (!test_updatePartialFailureAndRejectedFilename(port, server))
    {
        ++failures;
    }
    if (!test_contentUpdateCheckTaskStepStatusAndMultiStep(port))
    {
        ++failures;
    }
    if (!test_modUpdateDialogSkipDependenciesKeepsUpdates(port))
    {
        ++failures;
    }
    if (!test_updateFailsWhenNothingChecked(port))
    {
        ++failures;
    }
    if (!test_resolveDependenciesUnspecifiedLoaderAndPrerelease(port))
    {
        ++failures;
    }

    server.quit();
    server.wait();
    return failures == 0 ? 0 : 1;
}

#include "CliContentApp_test.moc"
