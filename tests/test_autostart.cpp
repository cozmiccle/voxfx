#include "common/autostart.h"

#include <catch2/catch_test_macros.hpp>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <cstdlib>

using namespace vfx;

TEST_CASE("start at login writes and removes an autostart entry") {
    QTemporaryDir cfg;
    REQUIRE(cfg.isValid());
    setenv("XDG_CONFIG_HOME", cfg.path().toUtf8().constData(), 1);
    REQUIRE(autostart::entryPath() == cfg.path() + "/autostart/voxfx.desktop");
    REQUIRE_FALSE(autostart::isEnabled());

    const QString cmd = "/var/home/jax ol/.local/opt/voxfx/voxfx"; // space in the path
    REQUIRE(autostart::setEnabled(true, cmd));
    REQUIRE(autostart::isEnabled());
    QFile f(autostart::entryPath());
    REQUIRE(f.open(QIODevice::ReadOnly));
    const QString text = QString::fromUtf8(f.readAll());
    REQUIRE(text.contains("Exec=\"/var/home/jax ol/.local/opt/voxfx/voxfx\" --tray\n"));
    REQUIRE(text.contains("Type=Application"));
    f.close();

    REQUIRE(autostart::setEnabled(false, cmd));
    REQUIRE_FALSE(autostart::isEnabled());
    REQUIRE_FALSE(QFile::exists(autostart::entryPath()));
    unsetenv("XDG_CONFIG_HOME");
}

TEST_CASE("autostart refuses a relative path and honours a disabled entry") {
    QTemporaryDir cfg;
    setenv("XDG_CONFIG_HOME", cfg.path().toUtf8().constData(), 1);
    QString err;
    REQUIRE_FALSE(autostart::setEnabled(true, "voxfx", &err));
    REQUIRE_FALSE(err.isEmpty());
    // An entry switched off in the desktop's settings counts as off.
    REQUIRE(autostart::setEnabled(true, "/usr/bin/voxfx"));
    QFile f(autostart::entryPath());
    REQUIRE(f.open(QIODevice::Append));
    f.write("Hidden=true\n");
    f.close();
    REQUIRE_FALSE(autostart::isEnabled());
    unsetenv("XDG_CONFIG_HOME");
}

TEST_CASE("Exec arguments are quoted per the desktop entry spec") {
    REQUIRE(autostart::quoteExecArg("/a b/c") == "\"/a b/c\"");
    REQUIRE(autostart::quoteExecArg("/x/$HOME\"q`\\") == "\"/x/\\$HOME\\\"q\\`\\\\\"");
}
