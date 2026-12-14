// SPDX-License-Identifier: GPL-3.0-only
#include <QTest>
#include <QTemporaryDir>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include "modplatform/flame/FlameInstanceCreationTask.h"

class FlameOverridesTest : public QObject {
    Q_OBJECT
private slots:
    void rejectsEscapingOverrides_data()
    {
        QTest::addColumn<QString>("overridePath");
        QTest::newRow("parent") << "../outside";
        QTest::newRow("nested-parent") << "nested/../../outside";
        QTest::newRow("sibling-prefix") << "../staging-other";
    }

    void rejectsEscapingOverrides()
    {
        QFETCH(QString, overridePath);
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const auto staging = temporary.filePath("staging");
        const auto outside = temporary.filePath(overridePath == "../staging-other" ? "staging-other" : "outside");
        QVERIFY(QDir().mkpath(staging + "/nested"));
        QVERIFY(QDir().mkpath(outside));
        QFile sentinel(outside + "/keep.txt");
        QVERIFY(sentinel.open(QIODevice::WriteOnly));
        sentinel.write("outside data must remain untouched");
        sentinel.close();
        // Make an unpatched move fail before it reaches any application/network code.
        QFile collision(staging + "/minecraft");
        QVERIFY(collision.open(QIODevice::ReadWrite));
        collision.write("existing destination");
        collision.flush();
        QJsonObject manifest{{"manifestType", "minecraftModpack"}, {"manifestVersion", 1},
                             {"name", "Traversal regression"}, {"overrides", overridePath},
                             {"minecraft", QJsonObject{{"version", "1.20.1"}}}};
        QFile manifestFile(staging + "/manifest.json");
        QVERIFY(manifestFile.open(QIODevice::WriteOnly));
        manifestFile.write(QJsonDocument(manifest).toJson());
        manifestFile.close();
        FlameCreationTask task(staging, nullptr, nullptr, {}, {});
        QVERIFY(!task.createInstance());
        // Rejection must precede even enumerating files from outside the staging folder.
        QVERIFY(!QFileInfo::exists(staging + "/flame/overrides.txt"));
        QVERIFY(sentinel.open(QIODevice::ReadOnly));
        QCOMPARE(sentinel.readAll(), QByteArray("outside data must remain untouched"));
        QVERIFY(collision.seek(0));
        QCOMPARE(collision.readAll(), QByteArray("existing destination"));
    }
};

QTEST_GUILESS_MAIN(FlameOverridesTest)
#include "FlameOverrides_test.moc"
