/*
 * Self-contained Browser10 test app.
 *
 * One .bar, one app process: this binary runs the test-app loop
 * (browser.c) and loads the BB10 engine library (libbb10engine.so) from
 * its own package directory, so nothing has to be deployed to the shared
 * runtime separately.
 */
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <process.h>
#include <sys/stat.h>

extern "C" int app_main(void);

typedef int (*EngineMain)(int, char**);

static EngineMain engineMain;

static void* appThread(void*)
{
    app_main();
    return nullptr;
}

static void findSelfDir(const char* argv0, char* dir, size_t size)
{
    // QNX: _cmdname() reports the path the process was invoked with.
    char exe[1024];
    if (_cmdname(exe) && strchr(exe, '/')) {
        char* slash = strrchr(exe, '/');
        *slash = 0;
        snprintf(dir, size, "%s", exe);
        return;
    }
    if (argv0 && strchr(argv0, '/')) {
        snprintf(dir, size, "%s", argv0);
        char* slash = strrchr(dir, '/');
        if (slash) {
            *slash = 0;
            return;
        }
    }
    snprintf(dir, size, ".");
}

static void setEnv(const char* name, const char* format, const char* dir)
{
    char value[1024];
    snprintf(value, sizeof value, format, dir);
    setenv(name, value, 1);
}


int main(int argc, char** argv)
{
    char dir[512];
    findSelfDir(argc > 0 ? argv[0] : nullptr, dir, sizeof dir);

    // The engine library needs libEGL.so.2/libGLESv2.so.2, but the device
    // ships .so.1. Point the .so.2 names at the real libraries from a
    // writable directory and put it first in the search path.
    const char* home = getenv("HOME");
    if (!home || !*home)
        home = "/tmp";
    char eglDir[512];
    snprintf(eglDir, sizeof eglDir, "%s/.bb10lib", home);
    mkdir(eglDir, 0755);
    char linkPath[600];
    snprintf(linkPath, sizeof linkPath, "%s/libEGL.so.2", eglDir);
    unlink(linkPath);
    symlink("/base/usr/lib/libEGL.so.1", linkPath);
    snprintf(linkPath, sizeof linkPath, "%s/libGLESv2.so.2", eglDir);
    unlink(linkPath);
    symlink("/base/usr/lib/libGLESv2.so.1", linkPath);
    setEnv("LD_LIBRARY_PATH", "%s/lib", dir);
    {
        char combined[1024];
        snprintf(combined, sizeof combined, "%s:%s:/base/usr/lib:/lib", eglDir, getenv("LD_LIBRARY_PATH"));
        setenv("LD_LIBRARY_PATH", combined, 1);
    }
    setEnv("GIO_EXTRA_MODULES", "%s/lib/gio/modules", dir);
    setEnv("SSL_CERT_FILE", "%s/etc/ssl/certs/ca-certificates.crt", dir);
    setEnv("WEBKIT_EXEC_PATH", "%s/libexec/wpe-webkit-2.0", dir);
    setEnv("WEBKIT_INJECTED_BUNDLE_PATH", "%s/lib/wpe-webkit-2.0/injected-bundle", dir);
    setEnv("ICU_DATA", "%s/share/icu", dir);
    setEnv("FONTCONFIG_FILE", "%s/etc/fonts/fonts.conf", dir);
    // The app's writable data dir mirrors the package name under /apps.
    char dataDir[512];
    const char* apps = strstr(dir, "/apps/");
    const char* appNative = strstr(dir, "/app/native");
    if (appNative) {
        // Installed layout: /accounts/1000/appdata/<pkg>/app/native
        size_t prefix = (size_t)(appNative - dir);
        snprintf(dataDir, sizeof dataDir, "%.*s/data", (int)prefix, dir);
        char tmpDir[600];
        snprintf(tmpDir, sizeof tmpDir, "%s/tmp", dataDir);
        mkdir(tmpDir, 0755);
        setenv("HOME", dataDir, 1);
        setenv("TMPDIR", tmpDir, 1);
        char stderrPath[600];
        snprintf(stderrPath, sizeof stderrPath, "%s/web-stderr.txt", dataDir);
        setenv("BB10_WEB_STDERR", stderrPath, 1);
    } else if (apps) {
        snprintf(dataDir, sizeof dataDir, "/accounts/1000/appdata/%s", apps + 6);
        char tmpDir[600];
        snprintf(tmpDir, sizeof tmpDir, "%s/tmp", dataDir);
        mkdir(tmpDir, 0755);
        setenv("HOME", dataDir, 1);
        setenv("TMPDIR", tmpDir, 1);
        char stderrPath[600];
        snprintf(stderrPath, sizeof stderrPath, "%s/web-stderr.txt", dataDir);
        setenv("BB10_WEB_STDERR", stderrPath, 1);
    } else
        setEnv("TMPDIR", "%s/tmp", dir);
    setEnv("BB10_TEST_SCRIPT", "%s/script.txt", dir);
    {
        const char* appHome = getenv("HOME");
        if (appHome && *appHome) {
            char logPath[1024];
            snprintf(logPath, sizeof logPath, "%s/debug-log.txt", appHome);
            setenv("BB10_TEST_LOG", logPath, 1);
        }
    }
    setenv("LANG", "en_US.UTF-8", 1);
    setenv("LC_ALL", "en_US.UTF-8", 1);
    const char* graphicsRoot = getenv("GRAPHICS_ROOT");
    if (!graphicsRoot) {
        setenv("GRAPHICS_ROOT", "/base/usr/lib/graphics/msm8960", 1);
        setenv("ADRENO", "A225", 1);
    }
    if (!getenv("BB10_ENGINE_AUTO_RESTART"))
        setenv("BB10_ENGINE_AUTO_RESTART", "1", 1);
    // Single-process engine: the WebProcess runs in this app process.
    // Live quad toggle: /tmp/bb10-debug-BB10_PRESENT_QUAD overrides the
    // default, so one installed package tests both modes.
    {
        char value[8] = { 0 };
        FILE* toggle = fopen("/tmp/bb10-debug-BB10_PRESENT_QUAD", "r");
        if (toggle) {
            if (fgets(value, sizeof value, toggle)) { }
            fclose(toggle);
        }
        for (size_t i = 0; value[i]; ++i) {
            if (value[i] == '\n' || value[i] == '\r' || value[i] == ' ' || value[i] == '\t') {
                value[i] = 0;
                break;
            }
        }
        setenv("BB10_PRESENT_QUAD", value[0] ? value : "1", 1);
    }
    {
        char stage[16] = { 0 };
        FILE* toggle = fopen("/tmp/bb10-debug-BB10_QUAD_STAGE", "r");
        if (toggle) {
            if (fgets(stage, sizeof stage, toggle)) { }
            fclose(toggle);
        }
        for (size_t i = 0; stage[i]; ++i) {
            if (stage[i] == '\n' || stage[i] == '\r' || stage[i] == ' ' || stage[i] == '\t') {
                stage[i] = 0;
                break;
            }
        }
        if (stage[0])
            setenv("BB10_QUAD_STAGE", stage, 1);
        else
            unsetenv("BB10_QUAD_STAGE");
    }
    {
        char part[16] = { 0 };
        FILE* toggle = fopen("/tmp/bb10-debug-BB10_QUAD_PART", "r");
        if (toggle) {
            if (fgets(part, sizeof part, toggle)) { }
            fclose(toggle);
        }
        for (size_t i = 0; part[i]; ++i) {
            if (part[i] == '\n' || part[i] == '\r' || part[i] == ' ' || part[i] == '\t') {
                part[i] = 0;
                break;
            }
        }
        if (part[0])
            setenv("BB10_QUAD_PART", part, 1);
        else
            unsetenv("BB10_QUAD_PART");
    }
    {
        char solid[8] = { 0 };
        FILE* toggle = fopen("/tmp/bb10-debug-BB10_QUAD_SOLID", "r");
        if (toggle) {
            if (fgets(solid, sizeof solid, toggle)) { }
            fclose(toggle);
        }
        for (size_t i = 0; solid[i]; ++i) {
            if (solid[i] == '\n' || solid[i] == '\r' || solid[i] == ' ' || solid[i] == '\t') {
                solid[i] = 0;
                break;
            }
        }
        if (solid[0])
            setenv("BB10_QUAD_SOLID", solid, 1);
        else
            unsetenv("BB10_QUAD_SOLID");
    }
    if (!getenv("BB10_ENGINE_PORT"))
        setenv("BB10_ENGINE_PORT", "8765", 1);
    if (!getenv("BB10_ENGINE_TOKEN"))
        setenv("BB10_ENGINE_TOKEN", "gate0token", 1);

    fprintf(stderr, "selfapp: dir='%s' HOME='%s' TMPDIR='%s' script='%s' log='%s'\n",
        dir, getenv("HOME") ? getenv("HOME") : "", getenv("TMPDIR") ? getenv("TMPDIR") : "",
        getenv("BB10_TEST_SCRIPT") ? getenv("BB10_TEST_SCRIPT") : "",
        getenv("BB10_TEST_LOG") ? getenv("BB10_TEST_LOG") : "");
    char path[1024];
    snprintf(path, sizeof path, "%s/lib/libbb10engine.so", dir);
    void* engine = dlopen(path, RTLD_NOW | RTLD_GLOBAL);
    if (!engine) {
        fprintf(stderr, "selfapp: cannot load %s: %s\n", path, dlerror());
        return 1;
    }
    engineMain = (EngineMain)dlsym(engine, "engine_main");
    if (!engineMain) {
        fprintf(stderr, "selfapp: no engine_main: %s\n", dlerror());
        return 1;
    }

    // The engine's GLib loop owns the main thread: WebKit's IPC dispatches
    // on the process main run loop. The app's Screen/BPS loop runs on a
    // worker thread.
    pthread_t thread;
    if (pthread_create(&thread, nullptr, appThread, nullptr) != 0)
        fprintf(stderr, "selfapp: app thread failed\n");

    return engineMain(argc, argv);
}
