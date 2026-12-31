// SPDX-License-Identifier: GPL-3.0-only
#include "updates/release.hpp"
#include "updates/package.hpp"
#include <QTemporaryDir>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <openssl/evp.h>
#include <cstdio>
#include <memory>

using namespace wd::updates;
#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "update check failed at %d: %s\n", __LINE__, #test); return 1; } } while (false)

static QByteArray hash(const QByteArray& b) {
    return QCryptographicHash::hash(b, QCryptographicHash::Sha256);
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    if (argc == 5) {
        const auto read = [&](int index) {
            QFile file(app.arguments()[index]);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        const auto release = parseRelease(read(1), "0.0.0+1");
        CHECK(verifyPair(release, read(2), read(3), QByteArray::fromHex(read(4).trimmed())));
        std::puts("External update signature matched both packages.");
        return 0;
    }
    if (argc == 3) {
        QFile json(app.arguments()[1]);
        CHECK(json.open(QFile::ReadOnly));
        const auto result = parseRelease(json.readAll(), app.arguments()[2]);
        CHECK(result.status != Status::Invalid);
        std::puts(result.status == Status::Available ? "new release" : "current");
        return 0;
    }
    const auto tag = QStringLiteral("v0.10.0");
    const auto root = releases().toString();
    const auto asset = [&](QString name, const QByteArray& data) {
        return QJsonObject{{"name", name}, {"state", "uploaded"}, {"size", double(data.size())},
            {"digest", "sha256:" + QString::fromLatin1(hash(data).toHex())},
            {"browser_download_url", root + "/download/" + tag + "/" + name}};
    };
    const auto mac = asset("WirelessDock-Host-0.10.0-61-arm64.dmg", "mac");
    const auto pc = asset("WirelessDockSetup-0.10.0-61-x64.exe", "pc");
    const auto sums = hash("mac").toHex() + "  " + mac["name"].toString().toUtf8() + "\n" +
                      hash("pc").toHex() + "  " + pc["name"].toString().toUtf8() + "\n";
    const auto list = asset("SHA256SUMS", sums);
    auto response = [&](QJsonArray items) {
        return QJsonObject{{"tag_name",tag}, {"draft",false}, {"prerelease",false},
                           {"html_url",root+"/tag/"+tag}, {"assets",items}};
    };
    auto parse = [](const QJsonObject& input, QString version="0.9.9+60") {
        return parseRelease(QJsonDocument(input).toJson(),version);
    };
    auto current = response({mac,pc,list});
    CHECK(parse(current).status == Status::Available);
    CHECK(parse(current,"0.10.0+61").status == Status::Current);
    CHECK(parse(current,"1.0.0+1").status == Status::Current);
    CHECK(parse(current,"0.9.0+62").status == Status::Invalid);
    CHECK(parse(current,"invalid").status == Status::Invalid);
    for(const auto field : {"prerelease","draft"}) {
        auto wrong = current; wrong[field] = true;
        CHECK(parse(wrong).status == Status::Invalid);
    }
    auto other = pc; other["browser_download_url"] = "https://example.org/setup.exe";
    CHECK(parse(response({mac,other,list})).status == Status::Invalid);
    CHECK(parse(response({mac,list})).status == Status::Invalid);
    CHECK(parse(response({mac,pc,pc,list})).status == Status::Invalid);
    CHECK(parse(response({mac,pc,asset("WirelessDockSetup-0.10.0-60-x64.exe","prev")})).status == Status::Invalid);
    CHECK(parse(response({mac,asset("WirelessDockSetup-0.10.0-60-x64.exe","prev"),list})).status == Status::Invalid);
    CHECK(permittedRedirect(QUrl("https://release-assets.githubusercontent.com/path")));
    CHECK(!permittedRedirect(QUrl("http://release-assets.githubusercontent.com/path")));
    CHECK(!permittedRedirect(QUrl("https://objects.githubusercontent.com.evil.invalid/path")));
    CHECK(!permittedRedirect(QUrl("https://localhost/path")));

    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(
        EVP_PKEY_Q_keygen(nullptr, nullptr, "ED25519"), EVP_PKEY_free);
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> ctx(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    CHECK(key && ctx);
    QByteArray pub(32, 0), sig(64, 0);
    size_t pubLen=32, sigLen=64;
    CHECK(EVP_PKEY_get_raw_public_key(key.get(), reinterpret_cast<unsigned char*>(pub.data()), &pubLen)==1);
    CHECK(EVP_DigestSignInit(ctx.get(), nullptr, nullptr, nullptr, key.get())==1);
    CHECK(EVP_DigestSign(ctx.get(), reinterpret_cast<unsigned char*>(sig.data()), &sigLen,
          reinterpret_cast<const unsigned char*>(sums.constData()), sums.size())==1);
    const auto signedList=asset("SHA256SUMS.sig",sig);
    auto release=parse(response({mac,pc,list,signedList}));
    CHECK(verifyPair(release,sums,sig,pub));
    QTemporaryDir cache;
    CHECK(cache.isValid());
    const auto path = cache.filePath("setup.exe");
    {
        Package part(path,release.windows);
        CHECK(part.open() && part.write("p") && !part.commit());
        CHECK(!QFile::exists(path));
    }
    {
        Package complete(path,release.windows);
        CHECK(complete.open() && complete.write("p") && complete.write("c"));
        CHECK(!QFile::exists(path) && complete.commit());
    }
    {
        Package invalid(path,release.windows);
        CHECK(invalid.open() && invalid.write("xx") && !invalid.commit());
    }
    {
        Package oversized(path,release.windows);
        CHECK(oversized.open() && !oversized.write("too big"));
    }
    QFile preserved(path);
    CHECK(preserved.open(QFile::ReadOnly) && preserved.readAll()=="pc");
    CHECK(!verifyPair(parse(current),sums,sig,pub));
    CHECK(!verifyPair(release,sums+" ",sig,pub));
    CHECK(!verifyPair(release,sums,sig,QByteArray(32,'x')));
    release.windows.digest=hash("replaced installer");
    CHECK(!verifyPair(release,sums,sig,pub));
    sig[2]=char(sig.at(2)^1);
    CHECK(!verifyPair(parse(response({mac,pc,list,asset("SHA256SUMS.sig",sig)})),sums,sig,pub));
    std::puts("Release selection, paired checksums, signatures and redirects passed");
    return 0;
}
