#include "cvatnative/inference/DetectorProcess.h"

#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QFile>
#include <gtest/gtest.h>

TEST(DetectorProcess, FindsRelocatedReleaseHelper)
{
    QTemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    const QDir root(directory.path());
    ASSERT_TRUE(root.mkpath(QStringLiteral("bin")));
    ASSERT_TRUE(root.mkpath(QStringLiteral("detector")));
#ifdef Q_OS_WIN
    const auto name = QStringLiteral("detector/cvat-detector.exe");
#else
    const auto name = QStringLiteral("detector/cvat-detector");
#endif
    QFile helper(root.absoluteFilePath(name));
    ASSERT_TRUE(helper.open(QIODevice::WriteOnly));
    helper.write("test");
    helper.close();
    ASSERT_TRUE(helper.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
    EXPECT_FALSE(cvat::bundledDetectorPath(directory.path()).isEmpty());
    EXPECT_FALSE(cvat::bundledDetectorPath(root.absoluteFilePath(QStringLiteral("bin"))).isEmpty());
    EXPECT_TRUE(cvat::bundledDetectorPath(root.absoluteFilePath(QStringLiteral("missing/nested"))).isEmpty());
}

TEST(DetectorProcess, SendsLargeScriptAndArgumentsOverStandardInput)
{
#ifdef Q_OS_WIN
    const auto python = QStandardPaths::findExecutable(QStringLiteral("python"));
#else
    const auto python = QStandardPaths::findExecutable(QStringLiteral("python3"));
#endif
    if (python.isEmpty()) GTEST_SKIP() << "Python is not available";

    QByteArray script = "import sys\nassert sys.argv[1:] == ['mep-text']\n"
                        "assert sys.stdin.buffer.read() == b'pngpayload'\nprint('ok')\n#";
    script.append(QByteArray(60000, 'x'));
    const auto payload = cvat::detectorInput(script, {QStringLiteral("mep-text")}, QByteArray("pngpayload"));
    QProcess process;
    process.start(python, {QStringLiteral("-c"), cvat::detectorBootstrap()});
    ASSERT_TRUE(process.waitForStarted(10000));
    ASSERT_EQ(process.write(payload), payload.size());
    process.closeWriteChannel();
    ASSERT_TRUE(process.waitForFinished(30000));
    EXPECT_EQ(process.exitStatus(), QProcess::NormalExit);
    EXPECT_EQ(process.exitCode(), 0) << process.readAllStandardError().constData();
    EXPECT_EQ(process.readAllStandardOutput().trimmed(), QByteArray("ok"));
}
