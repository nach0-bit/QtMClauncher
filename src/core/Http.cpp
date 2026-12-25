#include "core/Http.h"
#include "utils/FileManager.h"
#include <memory>

bool Http::get(const QString &url, QByteArray &out) {
    QNetworkRequest req((QUrl(url)));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("qtmclauncher/1.0"));
    req.setTransferTimeout(30000);
    std::unique_ptr<QNetworkReply> r(nam.get(req));
    QEventLoop loop;
    QObject::connect(r.get(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();
    if (r->error() != QNetworkReply::NoError) return false;
    out = r->readAll();
    return true;
}

bool Http::post(const QString &url, const QByteArray &json, QByteArray &out) {
    QNetworkRequest req((QUrl(url)));
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("qtmclauncher/1.0"));
    req.setTransferTimeout(30000);
    std::unique_ptr<QNetworkReply> r(nam.post(req, json));
    QEventLoop loop;
    QObject::connect(r.get(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();
    if (r->error() != QNetworkReply::NoError) return false;
    out = r->readAll();
    return true;
}

bool Http::getToFile(const QString &url, const QString &path, const std::function<void(qint64, qint64)> &prog) {
    QNetworkRequest req((QUrl(url)));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("qtmclauncher/1.0"));
    req.setTransferTimeout(60000);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path + ".part");
    lastError.clear();
    if (!f.open(QIODevice::WriteOnly)) { lastError = "no se pudo crear " + path + ": " + f.errorString(); return false; }
    std::unique_ptr<QNetworkReply> r(nam.get(req));
    QObject::connect(r.get(), &QNetworkReply::readyRead, [&] { f.write(r->readAll()); });
    if (prog) QObject::connect(r.get(), &QNetworkReply::downloadProgress, [&](qint64 a, qint64 b) { prog(a, b); });
    QEventLoop loop;
    QObject::connect(r.get(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();
    f.write(r->readAll());
    f.close();
    if (r->error() != QNetworkReply::NoError) { lastError = r->errorString(); QFile::remove(path + ".part"); return false; }
    QFile::remove(path);
    return QFile::rename(path + ".part", path);
}

bool fetchTask(Http &http, const Task &t, qint64 *downloaded) {
    if (downloaded) *downloaded = 0;
    if (t.sha1.isEmpty() ? QFile::exists(t.path) : fileMatchesSha1(t.path, t.sha1)) return true;
    if (t.url.isEmpty()) return false;
    for (int attempt = 0; attempt < 3; ++attempt) {
        QByteArray data;
        if (!http.get(t.url, data)) continue;
        if (downloaded) *downloaded += data.size();
        if (!t.sha1.isEmpty()
            && QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha1).toHex())
                   .compare(t.sha1, Qt::CaseInsensitive) != 0)
            continue;
        QDir().mkpath(QFileInfo(t.path).absolutePath());
        QSaveFile f(t.path);
        if (!f.open(QIODevice::WriteOnly)) continue;
        f.write(data);
        if (f.commit()) return true;
    }
    return false;
}
