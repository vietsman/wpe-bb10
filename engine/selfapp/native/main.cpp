/*
 * Self-contained Browser10 test app.
 *
 * One .bar, one app process: this binary runs the test-app loop
 * (browser.c) and loads the BB10 engine library (libbb10engine.so) from
 * its own package directory, so nothing has to be deployed to the shared
 * runtime separately.
 */
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <process.h>
#include <sys/stat.h>

extern "C" int app_main(void);

typedef int (*EngineMain)(int, char**);

extern "C" volatile int app_setup_complete;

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

/* ---- RAM runtime staging (/dev/shmem/var) --------------------------------
 *
 * Stage the runtime/network libraries, WPE child processes, injected bundle,
 * ICU data, CA bundle, engine library and GIO TLS module as flat files in the
 * RAM-backed /dev/shmem/var tree (and /dev/shmem/var/tmp for the GIO module).
 * QNX /dev/shmem cannot create directories from an app, so all files live
 * directly in those two existing directories.
 */
static int copyFileContents(const char* src, const char* dst, mode_t mode)
{
    /* Staged shmem files can be read-only after the first copy; restore
     * owner write before truncating. */
    chmod(dst, 0755);
    FILE* in = fopen(src, "rb");
    if (!in)
        return -1;
    FILE* out = fopen(dst, "wb");
    if (!out) {
        fclose(in);
        return -1;
    }
    char buffer[65536];
    int ok = 0;
    size_t n;
    while ((n = fread(buffer, 1, sizeof buffer, in)) > 0) {
        if (fwrite(buffer, 1, n, out) != n) {
            ok = -1;
            break;
        }
    }
    if (ferror(in))
        ok = -1;
    if (fclose(out) != 0)
        ok = -1;
    fclose(in);
    if (ok == 0)
        chmod(dst, (mode & 0777) | 0200);
    else
        unlink(dst);
    return ok;
}

static int readTrimmedFile(const char* path, char* out, size_t outSize)
{
    FILE* file = fopen(path, "r");
    if (!file)
        return -1;
    size_t count = fread(out, 1, outSize - 1, file);
    fclose(file);
    out[count] = 0;
    while (count > 0 && (out[count - 1] == '\n' || out[count - 1] == '\r'
            || out[count - 1] == ' ' || out[count - 1] == '\t'))
        out[--count] = 0;
    return (int)count;
}

struct StageFile {
    const char* relativePath;
    const char* flatName;
    mode_t mode;
};

static const StageFile stageFiles[] = {
    { "lib/libWPEWebKit-2.0.so.1", "libWPEWebKit-2.0.so.1", 0755 },
    { "libexec/wpe-webkit-2.0/WPEWebProcess", "WPEWebProcess", 0755 },
    { "libexec/wpe-webkit-2.0/WPENetworkProcess", "WPENetworkProcess", 0755 },
    { "lib/wpe-webkit-2.0/injected-bundle/libWPEInjectedBundle.so", "libWPEInjectedBundle.so", 0755 },
    { "share/icu/icudt76l.dat", "icudt76l.dat", 0644 },
    { "etc/ssl/certs/ca-certificates.crt", "ca-certificates.crt", 0644 },
    { "lib/libbb10engine.so", "libbb10engine.so", 0755 },
    { "lib/libglib-2.0.so.0", "libglib-2.0.so.0", 0755 },
    { "lib/libgobject-2.0.so.0", "libgobject-2.0.so.0", 0755 },
    { "lib/libgio-2.0.so.0", "libgio-2.0.so.0", 0755 },
    { "lib/libgmodule-2.0.so.0", "libgmodule-2.0.so.0", 0755 },
    { "lib/libgthread-2.0.so.0", "libgthread-2.0.so.0", 0755 },
    { "lib/libgirepository-2.0.so.0", "libgirepository-2.0.so.0", 0755 },
    { "lib/libsoup-3.0.so.0", "libsoup-3.0.so.0", 0755 },
    { "lib/libnghttp2.so.42", "libnghttp2.so.42", 0755 },
    { "lib/libpsl.so.8", "libpsl.so.8", 0755 },
    { "lib/gio/modules/libgioopenssl.so", "tmp/libgioopenssl.so", 0755 },
};

static int stageRuntime(const char* dir)
{
    const char* runtimeRoot = "/dev/shmem/var";
    char srcIdPath[600], srcId[128] = "", dstId[128] = "";
    char marker[600];
    snprintf(srcIdPath, sizeof srcIdPath, "%s/STAGE_ID", dir);
    if (readTrimmedFile(srcIdPath, srcId, sizeof srcId) <= 0)
        snprintf(srcId, sizeof srcId, "unversioned");
    snprintf(marker, sizeof marker, "%s/selfapp-stage.id", runtimeRoot);
    readTrimmedFile(marker, dstId, sizeof dstId);

    int candidate = strcmp(srcId, dstId) == 0;
    if (candidate) {
        /* Reuse the RAM stage whenever its marker matches and every staged
         * file exists.  Do not require eMMC package sizes to match: the RAM
         * stage can be hot-updated without rewriting 100 MB libraries to
         * eMMC, and eMMC writes on this device are slow and wear-sensitive. */
        for (const StageFile& staged : stageFiles) {
            char dst[1024];
            snprintf(dst, sizeof dst, "%s/%s", runtimeRoot, staged.flatName);
            struct stat stagedStat;
            if (stat(dst, &stagedStat) != 0 || !S_ISREG(stagedStat.st_mode)
                || stagedStat.st_size <= 0) {
                candidate = 0;
                break;
            }
        }
    }

    if (!candidate) {
        fprintf(stderr, "selfapp: staging RAM runtime in %s (id=%s)\n", runtimeRoot, srcId);
        mkdir(runtimeRoot, 0755);
        mkdir("/dev/shmem/var/tmp", 0755);
        int ok = 1;
        for (const StageFile& staged : stageFiles) {
            char src[1024], dst[1024];
            snprintf(src, sizeof src, "%s/%s", dir, staged.relativePath);
            snprintf(dst, sizeof dst, "%s/%s", runtimeRoot, staged.flatName);
            if (copyFileContents(src, dst, staged.mode) != 0) {
                fprintf(stderr, "selfapp: stage failed %s -> %s: %s\n",
                    src, dst, strerror(errno));
                ok = 0;
                break;
            }
        }
        if (ok) {
            FILE* file = fopen(marker, "w");
            if (file) {
                fprintf(file, "%s\n", srcId);
                fclose(file);
            } else {
                fprintf(stderr, "selfapp: stage marker write failed: %s\n", strerror(errno));
                ok = 0;
            }
        }
        if (!ok) {
            fprintf(stderr, "selfapp: RAM staging failed; using package runtime\n");
            return 0;
        }
        fprintf(stderr, "selfapp: RAM stage complete (%d files)\n",
            (int)(sizeof stageFiles / sizeof stageFiles[0]));
    } else
        fprintf(stderr, "selfapp: RAM stage reused (id=%s)\n", srcId);
    return 1;
}


int main(int argc, char** argv)
{
    char dir[512];
    findSelfDir(argc > 0 ? argv[0] : nullptr, dir, sizeof dir);

    int stageReady = stageRuntime(dir);
    const char* runtimeDir = stageReady ? "/dev/shmem/var" : nullptr;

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
    {
        char libDir[1024];
        if (runtimeDir)
            snprintf(libDir, sizeof libDir, "%s", runtimeDir);
        else
            snprintf(libDir, sizeof libDir, "%s/lib", dir);
        char combined[1024];
        snprintf(combined, sizeof combined, "%s:%s:/base/usr/lib:/lib", eglDir, libDir);
        setenv("LD_LIBRARY_PATH", combined, 1);
    }
    if (runtimeDir) {
        setEnv("GIO_EXTRA_MODULES", "%s/tmp", runtimeDir);
        setEnv("SSL_CERT_FILE", "%s/ca-certificates.crt", runtimeDir);
        setEnv("WEBKIT_EXEC_PATH", "%s", runtimeDir);
        setEnv("WEBKIT_INJECTED_BUNDLE_PATH", "%s", runtimeDir);
        setEnv("ICU_DATA", "%s", runtimeDir);
    } else {
        setEnv("GIO_EXTRA_MODULES", "%s/lib/gio/modules", dir);
        setEnv("SSL_CERT_FILE", "%s/etc/ssl/certs/ca-certificates.crt", dir);
        setEnv("WEBKIT_EXEC_PATH", "%s/libexec/wpe-webkit-2.0", dir);
        setEnv("WEBKIT_INJECTED_BUNDLE_PATH", "%s/lib/wpe-webkit-2.0/injected-bundle", dir);
        setEnv("ICU_DATA", "%s/share/icu", dir);
    }
    /* Match the stock Browser/system fontconfig: read the BB10 system config
     * with /base fonts and /var/fontconfig prebuilt caches. */
    setenv("FONTCONFIG_FILE", "/base/etc/fontconfig/fonts.conf", 1);
    setenv("FONTCONFIG_PATH", "/base/etc/fontconfig", 1);
    /* QNX HTTP/2 multiplexing stalls multi-resource pages; use HTTP/1.1. */
    setenv("SOUP_FORCE_HTTP1", "1", 1);
    /* Keep WPE state/cache directories off eMMC; only the cookie store is
     * persisted explicitly on eMMC (BB10_WPE_COOKIE_STORAGE below). */
    setenv("XDG_CACHE_HOME", "/dev/shmem/var", 1);
    setenv("XDG_DATA_HOME", "/dev/shmem/var", 1);
    setenv("XDG_CONFIG_HOME", "/dev/shmem/var", 1);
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
    } else if (apps) {
        /* Installed path may be /apps/<pkg>/native/main without the appdata
         * symlink; derive /accounts/1000/appdata/<pkg>/data from the package
         * name component only (apps + 6 points at "<pkg>/native"). */
        const char* pkg = apps + 6;
        const char* slash = strchr(pkg, '/');
        size_t pkgLength = slash ? (size_t)(slash - pkg) : strlen(pkg);
        snprintf(dataDir, sizeof dataDir, "/accounts/1000/appdata/%.*s/data",
            (int)pkgLength, pkg);
        char tmpDir[600];
        snprintf(tmpDir, sizeof tmpDir, "%s/tmp", dataDir);
        mkdir(tmpDir, 0755);
        setenv("HOME", dataDir, 1);
        setenv("TMPDIR", tmpDir, 1);
    } else
        setEnv("TMPDIR", "%s/tmp", dir);
    setEnv("BB10_TEST_SCRIPT", "%s/script.txt", dir);
    {
        const char* appHome = getenv("HOME");
        if (appHome && *appHome) {
            char logPath[1024];
            snprintf(logPath, sizeof logPath, "%s/debug-log.txt", appHome);
            setenv("BB10_TEST_LOG", logPath, 1);
            char stateDir[1024], cookiePath[1100];
            snprintf(stateDir, sizeof stateDir, "%s/.local", appHome);
            mkdir(stateDir, 0755);
            snprintf(stateDir, sizeof stateDir, "%s/.local/share", appHome);
            mkdir(stateDir, 0755);
            snprintf(stateDir, sizeof stateDir, "%s/.local/share/wpe", appHome);
            mkdir(stateDir, 0755);
            snprintf(cookiePath, sizeof cookiePath, "%s/cookies.sqlite", stateDir);
            setenv("BB10_WPE_COOKIE_STORAGE", cookiePath, 1);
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
    if (!getenv("BB10_ENGINE_PORT"))
        setenv("BB10_ENGINE_PORT", "8765", 1);
    if (!getenv("BB10_ENGINE_TOKEN"))
        setenv("BB10_ENGINE_TOKEN", "gate0token", 1);

    fprintf(stderr, "selfapp: dir='%s' HOME='%s' TMPDIR='%s' script='%s' log='%s'\n",
        dir, getenv("HOME") ? getenv("HOME") : "", getenv("TMPDIR") ? getenv("TMPDIR") : "",
        getenv("BB10_TEST_SCRIPT") ? getenv("BB10_TEST_SCRIPT") : "",
        getenv("BB10_TEST_LOG") ? getenv("BB10_TEST_LOG") : "");
    char path[1024];
    if (runtimeDir)
        snprintf(path, sizeof path, "%s/libbb10engine.so", runtimeDir);
    else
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

    /* Let the app thread finish Screen/BPS/touch-session setup before the
     * engine starts spawning WebKit child processes. */
    for (int i = 0; i < 3000 && !app_setup_complete; ++i)
        usleep(1000);

    return engineMain(argc, argv);
}
