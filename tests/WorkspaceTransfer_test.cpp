// SPDX-License-Identifier: GPL-3.0-only
#include <QTest>
#include <QTemporaryDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QCryptographicHash>
#include <QDir>
#include <QProcess>
#include "pxl/WorkspaceTransfer.h"
#include "archive/ArchiveWriter.h"
#include "archive/ArchiveReader.h"
#include "settings/INIFile.h"
#include "modplatform/packwiz/Packwiz.h"

class WorkspaceTransferTest : public QObject {
    Q_OBJECT
    static void put(const QString& path, const QByteArray& bytes)
    {
        QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(bytes), bytes.size());
    }
    static Pxl::Workspace fixture(const QString& root)
    {
        const QDir dir(root);
        put(dir.filePath("instance.cfg"), "[General]\nInstanceType=OneSix\nname=Survival\nPreLaunchCommand=bad\nJavaPath=/old/machine/java\nMaxMemAlloc=4096\nOverrideMemory=true\n");
        put(dir.filePath("mmc-pack.json"), R"({"formatVersion":1,"components":[{"uid":"net.minecraft","version":"1.20.1"},{"uid":"net.fabricmc.fabric-loader","version":"0.16.14"}]})");
        put(dir.filePath(".minecraft/mods/local.jar"), "local mod bytes");
        put(dir.filePath(".minecraft/config/settings.json"), "{\"value\":3}");
        put(dir.filePath(".minecraft/saves/World/level.dat"), "irreplaceable world");
        put(dir.filePath(".minecraft/screenshots/test.png"), "screenshot");
        put(dir.filePath(".minecraft/accounts.json"), "secret");
        put(dir.filePath(".minecraft/logs/latest.log"), "private log");
        INIFile metadata;
        if (metadata.loadFile(dir.filePath("instance.cfg"))) {
            metadata.set("PXLDescription", QString::fromUtf8("Выживание с другом\nМоды и приключения"));
            metadata.saveFile(dir.filePath("instance.cfg"));
        }
        Pxl::Workspace workspace;
        workspace.root = root;
        workspace.name = "Survival";
        workspace.group = "Favorites";
        return workspace;
    }

   private slots:
    void unsafePaths_data()
    {
        QTest::addColumn<QString>("path");
        for (const auto& path : { "../outside", "/absolute", "C:/file", "minecraft/../file", "minecraft//file", "a\\b", "AUX.txt", "file:ads", "trailing.", "a/NUL", "a/b " })
            QTest::newRow(path) << QString(path);
    }
    void unsafePaths()
    {
        QFETCH(QString, path);
        QVERIFY(!Pxl::safeRelativePath(path));
        QVERIFY(Pxl::safeRelativePath("minecraft/saves/My World/level.dat"));
    }
    void roundTripOffline()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const auto workspace = fixture(temp.path() + "/source/instances/test");
        const auto archive = temp.path() + "/pack.pxlconep";
        QVERIFY2(Pxl::exportArchive(archive, { workspace }, { "pxlconep", "offline", true, false }).isEmpty(), "export failed");
        Pxl::Manifest manifest;
        QCOMPARE(Pxl::inspectArchive(archive, manifest), QString());
        QCOMPARE(manifest.instances.size(), 1);
        QCOMPARE(manifest.instances[0].group, QString("Favorites"));
        const auto destination = temp.path() + "/restored";
        QVERIFY(QDir().mkpath(destination));
        Pxl::Workspace restored;
        QCOMPARE(Pxl::prepareArchiveInstance(archive, 0, destination, restored), QString());
        QCOMPARE(Pxl::verifyInstance(restored, destination), QString());
        QCOMPARE(Pxl::fileHash(destination + "/minecraft/saves/World/level.dat"),
                 Pxl::fileHash(workspace.root + "/.minecraft/saves/World/level.dat"));
        QVERIFY(!QFileInfo::exists(destination + "/minecraft/accounts.json"));
        QVERIFY(!QFileInfo::exists(destination + "/minecraft/logs/latest.log"));
        QVERIFY(!QFileInfo::exists(destination + "/minecraft/screenshots/test.png"));
        INIFile cfg;
        QVERIFY(cfg.loadFile(destination + "/instance.cfg"));
        QCOMPARE(cfg.get("PXLDescription", QString()).toString(), QString::fromUtf8("Выживание с другом\nМоды и приключения"));
        QVERIFY(!cfg.contains("PreLaunchCommand"));
        QVERIFY(!cfg.contains("JavaPath"));
        QCOMPARE(cfg.get("MaxMemAlloc", 0).toInt(), 4096);
        put(destination + "/minecraft/mods/local.jar", "corrupt");
        QVERIFY(!Pxl::verifyInstance(restored, destination).isEmpty());
    }
    void roundTripValidationCopy()
    {
        // Opt-in integration check against an explicitly prepared copy, never a live profile.
        const auto sourceRoot = qEnvironmentVariable("PXL_TRANSFER_VALIDATION_SOURCE");
        if (sourceRoot.isEmpty())
            QSKIP("Set PXL_TRANSFER_VALIDATION_SOURCE to an isolated instance copy for the integration check.");
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        Pxl::Workspace source;
        source.root = sourceRoot;
        source.name = "Hotfix validation copy";
        INIFile sourceSettings;
        QVERIFY(sourceSettings.loadFile(sourceRoot + "/instance.cfg"));
        for (const auto* format : {"pxlconep", "pxlt"}) {
            const auto archive = temporary.filePath(QString("copy.%1").arg(format));
            QCOMPARE(Pxl::exportArchive(archive, {source}, {format, "offline", true, false}), QString());
            Pxl::Manifest manifest;
            QCOMPARE(Pxl::inspectArchive(archive, manifest, nullptr, true), QString());
            QCOMPARE(manifest.instances.size(), 1);
            const auto destination = temporary.filePath(format);
            QVERIFY(QDir().mkpath(destination));
            Pxl::Workspace restored;
            QCOMPARE(Pxl::prepareArchiveInstance(archive, 0, destination, restored), QString());
            QCOMPARE(Pxl::verifyInstance(restored, destination), QString());
            int mods = 0, configs = 0, worlds = 0;
            for (const auto& file : manifest.instances[0].files) {
                if (!file.path.startsWith("minecraft/"))
                    continue;
                const auto relative = file.path.mid(QString("minecraft/").size());
                QCOMPARE(Pxl::fileHash(destination + "/" + file.path), Pxl::fileHash(sourceRoot + "/.minecraft/" + relative));
                mods += relative.startsWith("mods/") && relative.endsWith(".jar");
                configs += relative.startsWith("config/");
                worlds += relative.startsWith("saves/") && relative.endsWith("/level.dat");
            }
            QVERIFY(mods > 0);
            QVERIFY(configs > 0);
            QVERIFY(worlds > 0);
            INIFile settings;
            QVERIFY(settings.loadFile(destination + "/instance.cfg"));
            QCOMPARE(settings.get("MaxMemAlloc", 0), sourceSettings.get("MaxMemAlloc", 0));
            QCOMPARE(settings.get("OverrideMemory", false), sourceSettings.get("OverrideMemory", false));
            QFile sourceComponents(sourceRoot + "/mmc-pack.json");
            QFile restoredComponents(destination + "/mmc-pack.json");
            QVERIFY(sourceComponents.open(QIODevice::ReadOnly));
            QVERIFY(restoredComponents.open(QIODevice::ReadOnly));
            QCOMPARE(QJsonDocument::fromJson(restoredComponents.readAll()), QJsonDocument::fromJson(sourceComponents.readAll()));
            qInfo() << format << "round-trip verified:" << mods << "mod JARs," << configs << "config files," << worlds << "worlds";
        }
    }
    void transferTwoInstancesAndDefaultWorldExclusion()
    {
        QTemporaryDir temp;
        auto first = fixture(temp.path() + "/one");
        auto second = fixture(temp.path() + "/two");
        second.name = "Other";
        const auto path = temp.path() + "/transfer.pxlt";
        QCOMPARE(Pxl::exportArchive(path, { first, second }, { "pxlt", "thin", false, true }), QString());
        Pxl::Manifest manifest;
        QCOMPARE(Pxl::inspectArchive(path, manifest), QString());
        QCOMPARE(manifest.instances.size(), 2);
        for (int i = 0; i < 2; ++i) {
            const auto destination = temp.path() + QString("/restored%1").arg(i);
            QVERIFY(QDir().mkpath(destination));
            Pxl::Workspace restored;
            QCOMPARE(Pxl::prepareArchiveInstance(path, i, destination, restored), QString());
            QCOMPARE(Pxl::verifyInstance(restored, destination), QString());
            INIFile metadata;
            QVERIFY(metadata.loadFile(destination + "/instance.cfg"));
            QCOMPARE(metadata.get("PXLDescription", QString()).toString(), QString::fromUtf8("Выживание с другом\nМоды и приключения"));
            QVERIFY(!QFileInfo::exists(destination + "/minecraft/saves"));
            QVERIFY(QFileInfo::exists(destination + "/minecraft/screenshots/test.png"));
        }
    }
    void rejectMalformedManifestsAndReferences()
    {
        QTemporaryDir temp;
        auto workspace = fixture(temp.path() + "/source");
        const auto path = temp.path() + "/pack.pxlconep";
        QCOMPARE(Pxl::exportArchive(path, { workspace }, {}), QString());
        Pxl::Manifest manifest;
        QCOMPARE(Pxl::inspectArchive(path, manifest), QString());
        auto object = Pxl::toJson(manifest);
        object["formatVersion"] = 99;
        Pxl::Manifest parsed;
        QVERIFY(!Pxl::fromJson(object, parsed).isEmpty());
        object = Pxl::toJson(manifest);
        object["requires"] = QJsonArray{ "servers" };
        QVERIFY(!Pxl::fromJson(object, parsed).isEmpty());
        auto& files = manifest.instances[0].files;
        files.append(files.first());
        QVERIFY(!Pxl::fromJson(Pxl::toJson(manifest), parsed).isEmpty());
        files.removeLast();
        files[0].bundled = false;
        files[0].url = "http://127.0.0.1/secret";
        QVERIFY(!Pxl::fromJson(Pxl::toJson(manifest), parsed).isEmpty());
        files[0].url = "https://cdn.modrinth.com/file.jar";
        files[0].source = "modrinth";
        files[0].projectId = "exact-project";
        files[0].versionId = "exact-version";
        QCOMPARE(Pxl::fromJson(Pxl::toJson(manifest), parsed), QString());
    }
    void rejectPrivateArchiveContent_data()
    {
        QTest::addColumn<QString>("path");
        for (const auto& path : { "accounts.json", "launcher_accounts.json", "launcher_profiles.json",
                                 "usercache.json", "usernamecache.json", "session.json", "auth.json",
                                 "ACCOUNTS.JSON", "LaUnChEr_PrOfIlEs.JsOn", "logs/latest.log", "SESSION.LOCK" })
            QTest::newRow(path) << QString("minecraft/") + path;
    }
    void rejectPrivateArchiveContent()
    {
        QFETCH(QString, path);
        QTemporaryDir temp;
        const auto source = fixture(temp.path() + "/source");
        const auto archive = temp.path() + "/crafted.pxlconep";
        QCOMPARE(Pxl::exportArchive(archive, { source }, { "pxlconep", "offline", false, false }), QString());
        Pxl::Manifest manifest;
        QCOMPARE(Pxl::inspectArchive(archive, manifest), QString());
        auto file = manifest.instances[0].files.first();
        const QByteArray payload("private archive fixture");
        file.path = path;
        file.size = payload.size();
        file.sha256 = QCryptographicHash::hash(payload, QCryptographicHash::Sha256).toHex();
        file.bundled = true;
        manifest.instances[0].files = { file };
        {
            MMCZip::ArchiveWriter writer(archive);
            QVERIFY(writer.open());
            QVERIFY(writer.addFile("manifest.json", QJsonDocument(Pxl::toJson(manifest)).toJson()));
            QVERIFY(writer.addFile("instances/0/" + path, payload));
            QVERIFY(writer.close());
        }
        const auto staging = temp.path() + "/staging";
        QVERIFY(QDir().mkpath(staging));
        Pxl::Workspace prepared;
        QVERIFY(!Pxl::prepareArchiveInstance(archive, 0, staging, prepared).isEmpty());
        QVERIFY(QDir(staging).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden).isEmpty());
        QCOMPARE(Pxl::fileHash(source.root + "/.minecraft/accounts.json"),
                 QString(QCryptographicHash::hash(QByteArray("secret"), QCryptographicHash::Sha256).toHex()));
    }
    void rejectUnsafeArchiveAndCorruption()
    {
        QTemporaryDir temp;
        const auto archive = temp.path() + "/bad.pxlconep";
        {
            MMCZip::ArchiveWriter writer(archive);
            QVERIFY(writer.open());
            QVERIFY(writer.addFile("../outside", QByteArray("bad")));
            QVERIFY(writer.close());
        }
        Pxl::Manifest manifest;
        QVERIFY(!Pxl::inspectArchive(archive, manifest).isEmpty());
        QVERIFY(!QFileInfo::exists(temp.path() + "/outside"));
        auto source = fixture(temp.path() + "/source");
        QCOMPARE(Pxl::exportArchive(archive, { source }, { "pxlconep", "offline", false, false }), QString());
        QCOMPARE(Pxl::inspectArchive(archive, manifest), QString());
        {
            MMCZip::ArchiveWriter writer(archive);
            QVERIFY(writer.open());
            QVERIFY(writer.addFile("manifest.json", QJsonDocument(Pxl::toJson(manifest)).toJson()));
            for (const auto& file : manifest.instances[0].files)
                QVERIFY(writer.addFile("instances/0/" + file.path, QByteArray(file.size, 'x')));
            QVERIFY(writer.close());
        }
        const auto destination = temp.path() + "/restored";
        QVERIFY(QDir().mkpath(destination));
        Pxl::Workspace restored;
        QVERIFY(!Pxl::prepareArchiveInstance(archive, 0, destination, restored).isEmpty());
        QVERIFY(!QFileInfo::exists(destination + "/instance.cfg"));
    }
    void rejectLinkedStaging_data()
    {
        QTest::addColumn<bool>("archiveImport");
        QTest::newRow("archive") << true;
        QTest::newRow("launcher-copy") << false;
    }
    void rejectInvalidStaging_data()
    {
        QTest::addColumn<QString>("kind");
        QTest::newRow("missing") << QString("missing");
        QTest::newRow("file") << QString("file");
        QTest::newRow("nonempty") << QString("nonempty");
    }
    void rejectInvalidStaging()
    {
        QFETCH(QString, kind);
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const auto source = fixture(temp.path() + "/source");
        const auto staging = temp.path() + "/staging";
        if (kind == "file")
            put(staging, "keep");
        else if (kind == "nonempty")
            put(staging + "/.keep", "keep");
        const auto archive = temp.path() + "/pack.pxlconep";
        QCOMPARE(Pxl::exportArchive(archive, { source }, { "pxlconep", "offline", false, false }), QString());
        Pxl::Workspace restored;
        QVERIFY(!Pxl::prepareArchiveInstance(archive, 0, staging, restored).isEmpty());
        QVERIFY(!Pxl::copyLauncherInstance(source, staging).isEmpty());
        QVERIFY(!QFileInfo::exists(staging + "/instance.cfg"));
        if (kind != "missing") {
            QFile sentinel(kind == "file" ? staging : staging + "/.keep");
            QVERIFY(sentinel.open(QIODevice::ReadOnly));
            QCOMPARE(sentinel.readAll(), QByteArray("keep"));
        } else {
            QVERIFY(!QFileInfo::exists(staging));
        }
    }
    void rejectLinkedStaging()
    {
        QFETCH(bool, archiveImport);
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const auto source = fixture(temp.path() + "/source");
        const auto target = temp.path() + "/outside";
        const auto staging = temp.path() + "/staging";
        QVERIFY(QDir().mkpath(target));
#ifdef Q_OS_WIN
        if (QProcess::execute("cmd.exe", { "/c", "mklink", "/J", QDir::toNativeSeparators(staging),
                                          QDir::toNativeSeparators(target) }) != 0)
            QSKIP("Cannot create a directory junction on this filesystem.");
        QVERIFY(QFileInfo(staging).isJunction());
#else
        if (!QFile::link(target, staging))
            QSKIP("Cannot create a directory symlink on this filesystem.");
        QVERIFY(QFileInfo(staging).isSymLink());
#endif
        QString error;
        if (archiveImport) {
            const auto archive = temp.path() + "/pack.pxlconep";
            QCOMPARE(Pxl::exportArchive(archive, { source }, { "pxlconep", "offline", false, false }), QString());
            Pxl::Workspace restored;
            error = Pxl::prepareArchiveInstance(archive, 0, staging, restored);
        } else {
            error = Pxl::copyLauncherInstance(source, staging);
        }
        const bool targetUntouched = QDir(target).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden).isEmpty();
        // Remove the link itself before QTemporaryDir cleans up the fixture.
#ifdef Q_OS_WIN
        const bool linkRemoved = QDir().rmdir(staging);
#else
        const bool linkRemoved = QFile::remove(staging);
#endif
        QVERIFY(linkRemoved);
        QVERIFY(!error.isEmpty());
        QVERIFY(targetUntouched);
    }
    void sourceCopyAndCancellation()
    {
        QTemporaryDir temp;
        const auto workspace = fixture(temp.path() + "/launcher/instances/source");
        QVector<Pxl::Workspace> found;
        QCOMPARE(Pxl::scanLauncher(temp.path() + "/launcher", found), QString());
        QCOMPARE(found.size(), 1);
        const auto original = Pxl::fileHash(workspace.root + "/.minecraft/saves/World/level.dat");
        const auto destination = temp.path() + "/imported";
        QVERIFY(QDir().mkpath(destination));
        QCOMPARE(Pxl::copyLauncherInstance(found[0], destination), QString());
        INIFile copiedMetadata;
        QVERIFY(copiedMetadata.loadFile(destination + "/instance.cfg"));
        QCOMPARE(copiedMetadata.get("PXLDescription", QString()).toString(), QString::fromUtf8("Выживание с другом\nМоды и приключения"));
        QCOMPARE(Pxl::fileHash(destination + "/minecraft/saves/World/level.dat"), original);
        QCOMPARE(Pxl::fileHash(workspace.root + "/.minecraft/saves/World/level.dat"), original);
        QVERIFY(!Pxl::copyLauncherInstance(found[0], workspace.root).isEmpty());
        std::atomic_bool cancel{ true };
        const auto path = temp.path() + "/cancelled.pxlconep";
        put(path, "existing archive");
        const auto hash = Pxl::fileHash(path);
        QVERIFY(!Pxl::exportArchive(path, { workspace }, {}, &cancel).isEmpty());
        QCOMPARE(Pxl::fileHash(path), hash);
    }
    void smartPackUsesExistingMetadataAndBundlesModifiedFiles()
    {
        QTemporaryDir temp;
        auto workspace = fixture(temp.path() + "/source");
        Packwiz::V1::Mod metadata;
        metadata.slug = "project-slug-not-file-name";
        metadata.name = "Known Mod";
        metadata.filename = "local.jar";
        metadata.provider = ModPlatform::ResourceProvider::MODRINTH;
        metadata.project_id = "project-id";
        metadata.file_id = "exact-version";
        metadata.url = QUrl("https://cdn.modrinth.com/data/project-id/versions/exact-version/local.jar");
        metadata.mode = "url";
        metadata.hash_format = "sha256";
        metadata.hash = Pxl::fileHash(workspace.root + "/.minecraft/mods/local.jar");
        const QDir index(workspace.root + "/.minecraft/mods/.index");
        QVERIFY(QDir().mkpath(index.path()));
        Packwiz::V1::updateModIndex(index, metadata);
        const auto path = temp.path() + "/smart.pxlconep";
        QCOMPARE(Pxl::exportArchive(path, { workspace }, {}), QString());
        Pxl::Manifest manifest;
        QCOMPARE(Pxl::inspectArchive(path, manifest), QString());
        bool found = false;
        for (const auto& file : manifest.instances.first().files) {
            if (file.path != "minecraft/mods/local.jar") continue;
            found = true;
            QVERIFY(!file.bundled);
            QCOMPARE(file.projectId, QString("project-id"));
            QCOMPARE(file.versionId, QString("exact-version"));
        }
        QVERIFY(found);
        put(workspace.root + "/.minecraft/mods/local.jar", "locally changed mod");
        QCOMPARE(Pxl::exportArchive(path, { workspace }, {}), QString());
        QCOMPARE(Pxl::inspectArchive(path, manifest), QString());
        for (const auto& file : manifest.instances.first().files)
            if (file.path == "minecraft/mods/local.jar") QVERIFY(file.bundled);
    }
    void workspaceMetadataSurvivesRoundTrip()
    {
        QTemporaryDir temp;
        auto workspace = fixture(temp.path() + "/source");
        const QByteArray metadata = R"({"serverRelationship":{"id":"local-server","type":"fabric"},"custom":{"note":"preserve"}})";
        put(workspace.root + "/pxl-workspace.json", metadata);
        const auto path = temp.path() + "/metadata.pxlconep";
        QCOMPARE(Pxl::exportArchive(path, { workspace }, {}), QString());
        const auto staging = temp.path() + "/staging";
        QVERIFY(QDir().mkpath(staging));
        Pxl::Workspace restored;
        QCOMPARE(Pxl::prepareArchiveInstance(path, 0, staging, restored), QString());
        QCOMPARE(restored.metadata, QJsonDocument::fromJson(metadata).object());
        QFile saved(staging + "/pxl-workspace.json");
        QVERIFY(saved.open(QIODevice::ReadOnly));
        QCOMPARE(QJsonDocument::fromJson(saved.readAll()).object(), restored.metadata);
    }
    void launcherPreviewReportsVersionAndWorldPresence()
    {
        QTemporaryDir temp;
        fixture(temp.path() + "/launcher/instances/with-world");
        put(temp.path() + "/launcher/instances/empty/instance.cfg", "InstanceType=OneSix\nname=Empty\n");
        put(temp.path() + "/launcher/instances/empty/mmc-pack.json",
            R"({"formatVersion":1,"components":[{"uid":"net.minecraft","version":"1.21.1"}]})");
        QVector<Pxl::Workspace> found;
        QCOMPARE(Pxl::scanLauncher(temp.path() + "/launcher", found), QString());
        QCOMPARE(found.size(), 2);
        for (const auto& instance : found) {
            if (instance.name == "Empty") {
                QCOMPARE(instance.minecraftVersion, QString("1.21.1"));
                QVERIFY(!instance.worldsPresent);
                QVERIFY(!instance.screenshotsPresent);
            } else {
                QCOMPARE(instance.minecraftVersion, QString("1.20.1"));
                QVERIFY(instance.worldsPresent);
                QVERIFY(instance.screenshotsPresent);
            }
        }
    }
    void cancellationDuringExtractionDoesNotCreateInstanceMetadata()
    {
        QTemporaryDir temp;
        auto workspace = fixture(temp.path() + "/source");
        const auto archive = temp.path() + "/pack.pxlconep";
        QCOMPARE(Pxl::exportArchive(archive, { workspace }, { "pxlconep", "offline", true, true }), QString());
        const auto staging = temp.path() + "/staging";
        QVERIFY(QDir().mkpath(staging));
        std::atomic_bool cancelled{ false };
        Pxl::Workspace restored;
        const auto error = Pxl::prepareArchiveInstance(archive, 0, staging, restored, &cancelled,
            [&cancelled](qint64, qint64, const QString&) { cancelled.store(true); });
        QVERIFY(!error.isEmpty());
        QVERIFY(cancelled.load());
        QVERIFY(!QFileInfo::exists(staging + "/instance.cfg"));
        QCOMPARE(Pxl::fileHash(workspace.root + "/.minecraft/saves/World/level.dat"),
                 QString::fromLatin1(QCryptographicHash::hash("irreplaceable world", QCryptographicHash::Sha256).toHex()));
    }
    void rejectCaseAndDirectoryCollisions()
    {
        QTemporaryDir temp;
        const auto workspace = fixture(temp.path() + "/source");
        const auto archive = temp.path() + "/pack.pxlconep";
        QCOMPARE(Pxl::exportArchive(archive, { workspace }, {}), QString());
        Pxl::Manifest manifest, parsed;
        QCOMPARE(Pxl::inspectArchive(archive, manifest), QString());
        const auto original = manifest;
        auto duplicate = manifest.instances[0].files.first();
        duplicate.path = duplicate.path.toUpper();
        manifest.instances[0].files.append(duplicate);
        QVERIFY(!Pxl::fromJson(Pxl::toJson(manifest), parsed).isEmpty());
        manifest = original;
        duplicate = manifest.instances[0].files.first();
        duplicate.path = duplicate.path.left(duplicate.path.lastIndexOf('/'));
        manifest.instances[0].files.append(duplicate);
        QVERIFY(!Pxl::fromJson(Pxl::toJson(manifest), parsed).isEmpty());
    }
    void malformedLaterHeaderIsNotEndOfArchive()
    {
        QTemporaryDir temp;
        QByteArray header(512, '\0');
        header.replace(0, 3, "one");
        header.replace(100, 8, QByteArray("0000644\0", 8));
        header.replace(108, 8, QByteArray("0000000\0", 8));
        header.replace(116, 8, QByteArray("0000000\0", 8));
        header.replace(124, 12, QByteArray("00000000001\0", 12));
        header.replace(136, 12, QByteArray("00000000000\0", 12));
        header.replace(148, 8, QByteArray(8, ' '));
        header[156] = '0';
        header.replace(257, 6, QByteArray("ustar\0", 6));
        header.replace(263, 2, "00");
        unsigned checksum = 0;
        for (const auto byte : header) checksum += static_cast<unsigned char>(byte);
        const auto octal = QByteArray::number(checksum, 8).rightJustified(6, '0') + QByteArray("\0 ", 2);
        header.replace(148, 8, octal);
        const auto path = temp.path() + "/broken.tar";
        put(path, header + QByteArray("a") + QByteArray(511, '\0') + QByteArray(512, '!') + QByteArray(1024, '\0'));
        MMCZip::ArchiveReader reader(path);
        int seen = 0;
        QVERIFY(!reader.parse([&seen](MMCZip::ArchiveReader::File*) { ++seen; return true; }));
        QCOMPARE(seen, 1);
    }
};

QTEST_GUILESS_MAIN(WorkspaceTransferTest)
#include "WorkspaceTransfer_test.moc"
