// voxfx: PipeWire voice changer + soundboard.
//
//   voxfx                 start the app (or show the running one)
//   voxfx ctl <command>   control the running app, e.g. from a compositor key binding:
//                         play <name>, stop, mute, unmute, toggle-mute, ptt-down,
//                         ptt-up, preset <name>, bank <n>, list, show
#include "app.h"
#include "ui/main_window.h"
#include "ui/sound_dialogs.h"
#include "ui/theme.h"
#include "common/autostart.h"

#include <QApplication>
#include <QCoreApplication>
#include <QLocalSocket>
#include <QIcon>
#include <QMessageBox>
#include <QSettings>
#include <QTimer>

#include <QSessionManager>
#include <QSocketNotifier>

#include <csignal>
#include <cstdio>
#include <sys/socket.h>
#include <unistd.h>

namespace {

int runCtl(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QStringList words;
    for (int i = 2; i < argc; ++i) words << QString::fromLocal8Bit(argv[i]);
    if (words.isEmpty()) {
        fprintf(stderr, "usage: voxfx ctl play <name> | stop | mute | unmute | toggle-mute | "
                        "ptt-down | ptt-up | preset <name> | bank <n> | list | show\n");
        return 2;
    }
    QLocalSocket s;
    s.connectToServer(vfx::App::kCtlSocket);
    if (!s.waitForConnected(1000)) { fprintf(stderr, "voxfx is not running\n"); return 1; }
    s.write((words.join(' ') + "\n").toUtf8());
    s.flush();
    QByteArray reply;
    while (s.waitForReadyRead(1500)) {
        reply += s.readAll();
        if (reply.endsWith('\n')) break;
    }
    fputs(reply.constData(), stdout);
    return reply.startsWith("error") ? 1 : 0;
}

// If voxfx is already running, optionally bring its window up, and report true.
bool alreadyRunning(bool show) {
    QLocalSocket s;
    s.connectToServer(vfx::App::kCtlSocket);
    if (!s.waitForConnected(300)) return false;
    if (show) {
        s.write("show\n");
        s.flush();
        s.waitForReadyRead(500);
    }
    return true;
}

// SIGTERM/SIGINT/SIGHUP (e.g. logging out while voxfx runs in the tray) ->
// a normal quit, so settings and the library are saved. The handler only writes
// a byte to a socket; Qt picks it up on the main thread.
int g_sigFd[2] = {-1, -1};
void onSignal(int) {
    char c = 1;
    [[maybe_unused]] ssize_t n = ::write(g_sigFd[0], &c, 1);
}
void installQuitOnSignals(QObject* ctx) {
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, g_sigFd) != 0) return;
    auto* sn = new QSocketNotifier(g_sigFd[1], QSocketNotifier::Read, ctx);
    QObject::connect(sn, &QSocketNotifier::activated, ctx, [] {
        char c;
        [[maybe_unused]] ssize_t n = ::read(g_sigFd[1], &c, 1);
        QCoreApplication::quit();
    });
    struct sigaction sa {};
    sa.sa_handler = onSignal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    for (int sig : {SIGTERM, SIGINT, SIGHUP}) sigaction(sig, &sa, nullptr);
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 1 && QByteArray(argv[1]) == "ctl") return runCtl(argc, argv);
    if (argc > 1 && (QByteArray(argv[1]) == "--version" || QByteArray(argv[1]) == "-v")) {
        printf("voxfx %s\n", VOXFX_VERSION);
        return 0;
    }

    QApplication qapp(argc, argv);
    QApplication::setApplicationName("voxfx");
    QApplication::setOrganizationName("voxfx");
    QApplication::setDesktopFileName("voxfx");
    QApplication::setApplicationVersion(VOXFX_VERSION);
    QApplication::setWindowIcon(QIcon(":/voxfx.png"));
    QApplication::setQuitOnLastWindowClosed(false); // keeps running in the tray

    // --tray: started at login; come up hidden in the system tray.
    const bool trayMode = QCoreApplication::arguments().contains("--tray");
    if (alreadyRunning(!trayMode)) return 0;

    // Dark by default; "light" or "system" can be picked in the window.
    vfx::theme::apply(QSettings("voxfx", "voxfx").value("ui/theme", "dark").toString());

    vfx::App app;
    QString err;
    if (!app.start(&err)) {
        QMessageBox::critical(nullptr, "voxfx",
                              "Could not start the audio engine:\n" + err +
                                  "\n\nvoxfx needs PipeWire (most current distros use it by default).");
        return 1;
    }
    vfx::MainWindow w(app);
    if (trayMode) {
        // Stay hidden in the tray. If no tray shows up (e.g. GNOME without the
        // AppIndicator extension), show the window minimised so voxfx is reachable.
        QTimer::singleShot(16000, &w, [&w] { if (!w.hasTray()) w.showMinimized(); });
    } else if (!app.settings().startMinimized || !QSystemTrayIcon::isSystemTrayAvailable()) {
        w.show();
    }
    // Keep the login entry pointing at where voxfx lives now (e.g. after install.sh).
    if (vfx::autostart::isEnabled()) vfx::autostart::setEnabled(true, vfx::autostart::launchCommand());
    // First launch: offer to start at login (once; not during headless dev runs).
    if (!trayMode && !app.settings().askedAutostart && !qEnvironmentVariableIsSet("VOXFX_DEV"))
        QTimer::singleShot(900, &w, [&w] { w.askAboutAutostart(); });
    QObject::connect(&qapp, &QApplication::aboutToQuit, &app, &vfx::App::shutdown);
    installQuitOnSignals(&qapp);
    // Session manager asking before logout: save now, in case we're killed after.
    QObject::connect(&qapp, &QGuiApplication::commitDataRequest, &app, [&app](QSessionManager&) {
        app.saveSettings();
        app.saveLibrary();
    });

    // Dev aid: with VOXFX_DEV set, `voxfx ctl dev-screenshot <file>` saves the window;
    // "record:<file>" or "edit:<sound id>:<file>" capture those dialogs instead.
    QObject::connect(&app, &vfx::App::devScreenshotRequested, &w, [&w, &app](const QString& arg) {
        QDialog* d = nullptr;
        QString path = arg;
        if (arg.startsWith("record:")) {
            d = new vfx::RecordDialog(app, &w);
            path = arg.section(':', 1);
        } else if (arg.startsWith("edit:")) {
            d = new vfx::SoundDialog(app, arg.section(':', 1, 1), &w);
            path = arg.section(':', 2);
        }
        if (arg.startsWith("autostart:")) { // autostart:<file> captures the first-run question
            w.askAboutAutostart();
            path = arg.section(':', 1);
            QTimer::singleShot(400, &w, [&w, path] {
                for (QWidget* tl : QApplication::topLevelWidgets())
                    if (tl->isVisible() && qobject_cast<QMessageBox*>(tl)) { tl->grab().save(path); tl->close(); }
            });
            return;
        }
        if (arg.startsWith("size:")) { // size:<w>x<h>:<file>
            QStringList wh = arg.section(':', 1, 1).split('x');
            w.resize(wh.value(0).toInt(), wh.value(1).toInt());
            path = arg.section(':', 2);
            QTimer::singleShot(300, &w, [&w, path] { w.grab().save(path); });
            return;
        }
        if (!d) { w.show(); w.grab().save(path); return; }
        d->setAttribute(Qt::WA_DeleteOnClose);
        d->show();
        QTimer::singleShot(400, d, [d, path] { d->grab().save(path); d->close(); });
    });
    // Dev aid for headless runs/CI: VOXFX_DEV_SCREENSHOT=out.png saves the window
    // after a short delay; VOXFX_DEV_QUIT_MS=<ms> quits after that long.
    if (QString shot = qEnvironmentVariable("VOXFX_DEV_SCREENSHOT"); !shot.isEmpty())
        QTimer::singleShot(2500, &w, [&w, shot] { w.show(); w.grab().save(shot); });
    if (int ms = qEnvironmentVariableIntValue("VOXFX_DEV_QUIT_MS"); ms > 0)
        QTimer::singleShot(ms, &qapp, &QApplication::quit);
    return qapp.exec();
}
