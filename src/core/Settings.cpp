#include "cvatnative/core/Settings.h"

#include <QDir>
#include <QSettings>
#include <QStandardPaths>

#include <algorithm>

namespace cvat {

class Settings::Private {
public:
    QSettings settings{QSettings::IniFormat, QSettings::UserScope,
                       QStringLiteral("cvat-native"), QStringLiteral("cvat-native")};
};

Settings& Settings::instance()
{
    static Settings settings;
    return settings;
}

Settings::Settings() : d(new Private) {}

QString Settings::serverUrl() const
{
    return d->settings.value(QStringLiteral("server/url"), QStringLiteral("http://localhost:8080"))
        .toString();
}

void Settings::setServerUrl(const QString& url) { d->settings.setValue(QStringLiteral("server/url"), url); }

QString Settings::username() const
{
    return d->settings.value(QStringLiteral("server/username")).toString();
}

void Settings::setUsername(const QString& username)
{
    d->settings.setValue(QStringLiteral("server/username"), username);
}

QString Settings::authScheme() const
{
    return d->settings.value(QStringLiteral("server/authScheme"), QStringLiteral("token")).toString();
}

void Settings::setAuthScheme(const QString& scheme)
{
    d->settings.setValue(QStringLiteral("server/authScheme"), scheme);
}

int Settings::requestTimeoutMs() const
{
    return d->settings.value(QStringLiteral("network/timeoutMs"), 30000).toInt();
}

void Settings::setRequestTimeoutMs(int ms) { d->settings.setValue(QStringLiteral("network/timeoutMs"), ms); }

int Settings::maxRetries() const
{
    return d->settings.value(QStringLiteral("network/maxRetries"), 2).toInt();
}

void Settings::setMaxRetries(int retries) { d->settings.setValue(QStringLiteral("network/maxRetries"), retries); }

int Settings::memoryCacheMiB() const
{
    return d->settings.value(QStringLiteral("cache/memoryMiB"), 256).toInt();
}

void Settings::setMemoryCacheMiB(int mib) { d->settings.setValue(QStringLiteral("cache/memoryMiB"), mib); }

int Settings::diskCacheMiB() const
{
    return d->settings.value(QStringLiteral("cache/diskMiB"), 1024).toInt();
}

void Settings::setDiskCacheMiB(int mib) { d->settings.setValue(QStringLiteral("cache/diskMiB"), mib); }

int Settings::autosaveSeconds() const
{
    return d->settings.value(QStringLiteral("editing/autosaveSeconds"), 15).toInt();
}

void Settings::setAutosaveSeconds(int seconds)
{
    d->settings.setValue(QStringLiteral("editing/autosaveSeconds"), seconds);
}

bool Settings::remoteAutosave() const
{
    return d->settings.value(QStringLiteral("editing/remoteAutosave"), false).toBool();
}

void Settings::setRemoteAutosave(bool enabled)
{
    d->settings.setValue(QStringLiteral("editing/remoteAutosave"), enabled);
}

bool Settings::showDeletedFrames() const
{
    return d->settings.value(QStringLiteral("view/showDeletedFrames"), false).toBool();
}

void Settings::setShowDeletedFrames(bool enabled)
{
    d->settings.setValue(QStringLiteral("view/showDeletedFrames"), enabled);
}

QString Settings::themeMode() const
{
    return d->settings.value(QStringLiteral("appearance/theme"), QStringLiteral("system")).toString();
}

void Settings::setThemeMode(const QString& mode)
{
    d->settings.setValue(QStringLiteral("appearance/theme"), mode);
}

QString Settings::guideColor() const
{
    return d->settings.value(QStringLiteral("appearance/guideColor"), QStringLiteral("#e61e1e")).toString();
}

void Settings::setGuideColor(const QString& color)
{
    d->settings.setValue(QStringLiteral("appearance/guideColor"), color);
}

QString Settings::fontFamily() const
{
    return d->settings.value(QStringLiteral("appearance/fontFamily"), QString()).toString();
}

void Settings::setFontFamily(const QString& family)
{
    d->settings.setValue(QStringLiteral("appearance/fontFamily"), family);
}

int Settings::fontPointSize() const
{
    return d->settings.value(QStringLiteral("appearance/fontPointSize"), 0).toInt();
}

void Settings::setFontPointSize(int size)
{
    d->settings.setValue(QStringLiteral("appearance/fontPointSize"), size);
}

bool Settings::showMiniMap() const
{
    return d->settings.value(QStringLiteral("view/showMiniMap"), true).toBool();
}

void Settings::setShowMiniMap(bool enabled)
{
    d->settings.setValue(QStringLiteral("view/showMiniMap"), enabled);
}

bool Settings::guideSeen() const
{
    return d->settings.value(QStringLiteral("help/guideSeen"), false).toBool();
}

void Settings::setGuideSeen(bool seen)
{
    d->settings.setValue(QStringLiteral("help/guideSeen"), seen);
}

bool Settings::multiLabelCopy() const
{
    return d->settings.value(QStringLiteral("editing/multiLabelCopy"), false).toBool();
}

void Settings::setMultiLabelCopy(bool enabled)
{
    d->settings.setValue(QStringLiteral("editing/multiLabelCopy"), enabled);
}

bool Settings::autoDrawAfterCreate() const
{
    return d->settings.value(QStringLiteral("editing/autoDrawAfterCreate"), false).toBool();
}

void Settings::setAutoDrawAfterCreate(bool enabled)
{
    d->settings.setValue(QStringLiteral("editing/autoDrawAfterCreate"), enabled);
}

int Settings::autoDrawDelayMs() const
{
    return std::clamp(d->settings.value(QStringLiteral("editing/autoDrawDelayMs"), 150).toInt(),
                      0, 10000);
}

void Settings::setAutoDrawDelayMs(int ms)
{
    d->settings.setValue(QStringLiteral("editing/autoDrawDelayMs"), std::clamp(ms, 0, 10000));
}

bool Settings::autoPasteAfterCreate() const
{
    return d->settings.value(QStringLiteral("editing/autoPasteAfterCreate"), false).toBool();
}

void Settings::setAutoPasteAfterCreate(bool enabled)
{
    d->settings.setValue(QStringLiteral("editing/autoPasteAfterCreate"), enabled);
}

int Settings::autoPasteDelayMs() const
{
    return std::clamp(d->settings.value(QStringLiteral("editing/autoPasteDelayMs"), 150).toInt(),
                      0, 10000);
}

void Settings::setAutoPasteDelayMs(int ms)
{
    d->settings.setValue(QStringLiteral("editing/autoPasteDelayMs"), std::clamp(ms, 0, 10000));
}

bool Settings::checkUpdatesOnStartup() const
{
    return d->settings.value(QStringLiteral("updates/checkOnStartup"), true).toBool();
}

void Settings::setCheckUpdatesOnStartup(bool enabled)
{
    d->settings.setValue(QStringLiteral("updates/checkOnStartup"), enabled);
}

QString Settings::ignoredUpdateVersion() const
{
    return d->settings.value(QStringLiteral("updates/ignoredVersion")).toString();
}

void Settings::setIgnoredUpdateVersion(const QString& version)
{
    d->settings.setValue(QStringLiteral("updates/ignoredVersion"), version);
}

QString Settings::updateInstallDirectory() const
{
    return d->settings.value(QStringLiteral("updates/installDirectory")).toString();
}

void Settings::setUpdateInstallDirectory(const QString& directory)
{
    d->settings.setValue(QStringLiteral("updates/installDirectory"), directory);
}

namespace {

int boundLabel(const QSettings& settings, const QString& key, int digit, int labelId)
{
    if (digit < 0 || digit > 9) {
        return -1;
    }
    const QVariant stored = settings.value(key.arg(digit));
    if (stored.isValid()) {
        return stored.toInt();
    }
    // Migrate the former shared Ctrl/Alt binding, if one was saved.
    return settings.value(QStringLiteral("hotkeys/label%1").arg(digit), labelId).toInt();
}

void saveBinding(QSettings& settings, const QString& key, int digit, int labelId)
{
    if (digit >= 0 && digit <= 9) {
        settings.setValue(key.arg(digit), labelId);
    }
}

} // namespace

int Settings::ctrlHotkeyLabel(int digit) const
{
    return boundLabel(d->settings, QStringLiteral("hotkeys/ctrl%1"), digit, -1);
}

void Settings::setCtrlHotkeyLabel(int digit, int labelId)
{
    saveBinding(d->settings, QStringLiteral("hotkeys/ctrl%1"), digit, labelId);
}

int Settings::altHotkeyLabel(int digit) const
{
    return boundLabel(d->settings, QStringLiteral("hotkeys/alt%1"), digit, -1);
}

void Settings::setAltHotkeyLabel(int digit, int labelId)
{
    saveBinding(d->settings, QStringLiteral("hotkeys/alt%1"), digit, labelId);
}

QStringList Settings::actionShortcuts(const QString& action, const QStringList& defaults) const
{
    return d->settings.value(QStringLiteral("shortcuts/") + action, defaults).toStringList();
}

void Settings::setActionShortcuts(const QString& action, const QStringList& shortcuts)
{
    d->settings.setValue(QStringLiteral("shortcuts/") + action, shortcuts);
}

QString Settings::cacheDirectory() const
{
    const QString root = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    const QString dir = root.isEmpty()
        ? QDir::homePath() + QStringLiteral("/.cache/cvat-native")
        : root;
    QDir().mkpath(dir);
    return dir;
}

QString Settings::dataDirectory() const
{
    QString root = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (root.isEmpty()) {
        root = QDir::homePath() + QStringLiteral("/.local/share/cvat-native");
    }
    QDir().mkpath(root);
    return root;
}

QString Settings::databasePath() const
{
    return dataDirectory() + QStringLiteral("/cache.sqlite3");
}

void Settings::sync() { d->settings.sync(); }

} // namespace cvat
