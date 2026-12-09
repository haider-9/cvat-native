#pragma once

#include <QStringList>

namespace cvat {

class Settings {
public:
    static Settings& instance();

    QString serverUrl() const;
    void setServerUrl(const QString& url);

    QString username() const;
    void setUsername(const QString& username);

    QString authScheme() const; // "token" (login key) or "bearer" (personal access token)
    void setAuthScheme(const QString& scheme);

    int requestTimeoutMs() const;
    void setRequestTimeoutMs(int ms);

    int maxRetries() const;
    void setMaxRetries(int retries);

    int memoryCacheMiB() const;
    void setMemoryCacheMiB(int mib);

    int diskCacheMiB() const;
    void setDiskCacheMiB(int mib);

    int autosaveSeconds() const;
    void setAutosaveSeconds(int seconds);

    bool remoteAutosave() const;
    void setRemoteAutosave(bool enabled);

    bool showDeletedFrames() const;
    void setShowDeletedFrames(bool enabled);

    QString cacheDirectory() const;
    QString dataDirectory() const;
    QString databasePath() const;

    QString themeMode() const; // "system", "light" or "dark"
    void setThemeMode(const QString& mode);

    QString guideColor() const; // "#rrggbb"
    void setGuideColor(const QString& color);

    QString fontFamily() const; // empty = application default
    void setFontFamily(const QString& family);

    int fontPointSize() const; // 0 = application default
    void setFontPointSize(int size);

    bool showMiniMap() const;
    void setShowMiniMap(bool enabled);

    // The guide opens automatically the first time a job workspace is shown.
    bool guideSeen() const;
    void setGuideSeen(bool seen);

    bool multiLabelCopy() const; // area-select + copy/paste several labels at once
    void setMultiLabelCopy(bool enabled);

    // Re-dispatch N or V a short delay after a shape is created, so repeated
    // drawing/pasting does not need a key press for every object.
    bool autoDrawAfterCreate() const;
    void setAutoDrawAfterCreate(bool enabled);
    int autoDrawDelayMs() const;
    void setAutoDrawDelayMs(int ms);
    bool autoPasteAfterCreate() const;
    void setAutoPasteAfterCreate(bool enabled);
    int autoPasteDelayMs() const;
    void setAutoPasteDelayMs(int ms);

    bool checkUpdatesOnStartup() const;
    void setCheckUpdatesOnStartup(bool enabled);

    QString ignoredUpdateVersion() const;
    void setIgnoredUpdateVersion(const QString& version);

    // Empty = derive it from the running executable (bin/ parent on Linux,
    // application directory on Windows).
    QString updateInstallDirectory() const;
    void setUpdateInstallDirectory(const QString& directory);

    // Digit 0..9 -> label id for the two independent shortcut sets.
    // -1 = unbound. Old shared bindings are used as a fallback for both.
    int ctrlHotkeyLabel(int digit) const;
    void setCtrlHotkeyLabel(int digit, int labelId);
    int altHotkeyLabel(int digit) const;
    void setAltHotkeyLabel(int digit, int labelId);

    QStringList actionShortcuts(const QString& action, const QStringList& defaults) const;
    void setActionShortcuts(const QString& action, const QStringList& shortcuts);

    void sync();

private:
    Settings();
    class Private;
    Private* d;
};

} // namespace cvat
