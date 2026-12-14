#pragma once

#include <QDir>
#include <QStandardPaths>
#include <QString>

#ifdef Q_OS_ANDROID
#include <QJniObject>
#endif

// Where the app writes files a USER may have to retrieve.
//
// Header-only so it costs no link dependency: webdebuglogger.cpp is added per test
// target, while translationmanager.cpp, a caller, is in the shared test library.
//
// On Android this resolves to external storage via StorageHelper.getLogsPath(), so
// the file survives an APK update and can be opened by the person reading the log.
// A copy that fell back to AppDataLocation there would name a file in the log that
// is unreachable without adb.
namespace DecenzaPaths {

// Creates the directory if needed. Never empty: falls back to AppDataLocation
// when the Android call is unavailable, which is also the desktop answer.
inline QString logsDirectory()
{
    QString dir;
#ifdef Q_OS_ANDROID
    QJniObject javaPath = QJniObject::callStaticObjectMethod(
        "io/github/kulitorum/decenza_de1/StorageHelper",
        "getLogsPath",
        "()Ljava/lang/String;");
    if (javaPath.isValid())
        dir = javaPath.toString();
#endif
    if (dir.isEmpty())
        dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir;
}

}  // namespace DecenzaPaths
