#pragma once

#include <QByteArray>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QStringList>

namespace cvat {

inline QString bundledDetectorPath(const QString& appDirectory)
{
#ifdef Q_OS_WIN
    const auto name = QStringLiteral("cvat-detector.exe");
#else
    const auto name = QStringLiteral("cvat-detector");
#endif
    for (const auto& root : {appDirectory, QDir(appDirectory).absoluteFilePath(QStringLiteral(".."))}) {
        const QFileInfo helper(QDir(root).absoluteFilePath(QStringLiteral("detector/") + name));
        if (helper.isFile() && helper.isExecutable()) return helper.absoluteFilePath();
    }
    return {};
}

// Keep Python's command line small on Windows; the script, arguments and image
// are sent over stdin. The bootstrap consumes one JSON line and leaves the
// remaining image bytes available to the detector via sys.stdin.buffer.
inline QString detectorBootstrap()
{
    return QStringLiteral("import sys,json,base64; "
                          "m=json.loads(sys.stdin.buffer.readline()); "
                          "sys.argv=['detector']+m['args']; "
                          "exec(compile(base64.b64decode(m['script']),'<detector>','exec'),"
                          "{'__name__':'__main__'})");
}

inline QByteArray detectorInput(const QByteArray& script, const QStringList& arguments,
                                const QByteArray& image)
{
    QJsonArray args;
    for (const auto& argument : arguments) args.append(argument);
    QJsonObject metadata;
    metadata.insert(QStringLiteral("script"), QString::fromLatin1(script.toBase64()));
    metadata.insert(QStringLiteral("args"), args);
    QByteArray input = QJsonDocument(metadata).toJson(QJsonDocument::Compact);
    input.append('\n');
    input.append(image);
    return input;
}
}
