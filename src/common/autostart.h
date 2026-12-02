#pragma once
// "Start at login" via the freedesktop autostart spec: a desktop entry in
// ~/.config/autostart/ that KDE, GNOME and other desktops launch at login.
// voxfx is started with --tray so it comes up hidden in the system tray.
#include <QString>

namespace vfx::autostart {

QString entryPath();     // ~/.config/autostart/voxfx.desktop (honours XDG_CONFIG_HOME)
bool isEnabled();
// command: the program to start (absolute path). Returns false and sets error on failure.
bool setEnabled(bool on, const QString& command, QString* error = nullptr);
// Path to launch voxfx with: the portable bundle's launcher if we were started
// through it (VOXFX_LAUNCHER), otherwise this executable.
QString launchCommand();
// Quotes a path for a desktop entry's Exec= line (spec-compliant escaping).
QString quoteExecArg(const QString& arg);

} // namespace vfx::autostart
