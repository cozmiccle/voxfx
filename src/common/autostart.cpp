#include "common/autostart.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>

namespace vfx::autostart {

QString entryPath() {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation))
        .filePath("autostart/voxfx.desktop");
}

bool isEnabled() {
    QFile f(entryPath());
    if (!f.open(QIODevice::ReadOnly)) return false;
    // Respect an entry the user disabled in their desktop's settings.
    const QString text = QString::fromUtf8(f.readAll());
    return !text.contains("\nHidden=true") && !text.contains("X-GNOME-Autostart-enabled=false");
}

QString quoteExecArg(const QString& arg) {
    // Desktop Entry spec: inside double quotes, escape " ` $ and \ with a backslash.
    QString q;
    for (QChar c : arg) {
        if (c == '"' || c == '`' || c == '$' || c == '\\') q += '\\';
        q += c;
    }
    return '"' + q + '"';
}

QString launchCommand() {
    const QString launcher = qEnvironmentVariable("VOXFX_LAUNCHER");
    if (!launcher.isEmpty()) {
        // Portable bundle: if it's been installed with install.sh, point at the
        // installed copy, so autostart survives deleting the downloaded folder.
        const QString installed = QDir::home().filePath(".local/opt/voxfx/voxfx");
        if (QFileInfo(installed).isExecutable()) return installed;
        if (QFileInfo(launcher).isExecutable()) return launcher;
    }
    return QCoreApplication::applicationFilePath();
}

bool setEnabled(bool on, const QString& command, QString* error) {
    const QString path = entryPath();
    if (!on) {
        if (QFile::exists(path) && !QFile::remove(path)) {
            if (error) *error = "couldn't remove " + path;
            return false;
        }
        return true;
    }
    if (command.isEmpty() || !QFileInfo(command).isAbsolute()) {
        if (error) *error = "don't know where voxfx is installed";
        return false;
    }
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error) *error = f.errorString();
        return false;
    }
    const QString entry =
        "[Desktop Entry]\n"
        "Type=Application\n"
        "Name=voxfx\n"
        "Comment=Start voxfx in the system tray at login\n"
        "Exec=" + quoteExecArg(command) + " --tray\n"
        "Icon=voxfx\n"
        "Terminal=false\n"
        "X-GNOME-Autostart-enabled=true\n"
        "X-KDE-autostart-after=panel\n"; // start once the panel (and its tray) exists
    f.write(entry.toUtf8());
    if (!f.commit()) {
        if (error) *error = f.errorString();
        return false;
    }
    return true;
}

} // namespace vfx::autostart
