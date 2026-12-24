/*
 * Brochure - a BB10 browser with a web-technology UI on the WPE engine.
 *
 * This native shell owns only what a web page cannot:
 *   - the BB10 Screen application window and window group,
 *   - starting and supervising the WPE engine (a child process),
 *   - the virtual keyboard (the engine asks for it over UDP; typed keys are
 *     forwarded back to the engine).
 *
 * Everything the user sees is HTML/CSS/JS: the shell creates one engine view
 * for the chrome, loads assets/chrome into it, and the chrome creates and
 * drives the page view through the engine's HTTP API.
 */
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>

#include <bps/bps.h>
#include <bps/screen.h>
#include <bps/virtualkeyboard.h>
#include <screen/screen.h>

#define BROWSER_GROUP "brochure"
#define ENGINE_PORT 8785
#define ENGINE_TOKEN "brochure"
#define INPUT_PORT 8786
#define VKB_PORT 8767
static int screenWidth = 720;
static int screenHeight = 720;
static int pxPerDu = 8;

static char appDir[512];
static char homeDir[512];
static char logPath[600];
static pid_t enginePid = -1;
static int inputSocket = -1;
static struct sockaddr_in inputAddress;
static FILE *logFile;
static int stageReady = 0;
static const char *runtimeRoot = "/dev/shmem/var";
static const char *runtimeAux = "/dev/shmem/var/tmp";

static void logf_(const char *format, ...)
{
    if (!logFile && logPath[0])
        logFile = fopen(logPath, "a");
    if (!logFile)
        return;
    fprintf(logFile, "[%ld] ", (long)time(NULL));
    va_list args;
    va_start(args, format);
    vfprintf(logFile, format, args);
    va_end(args);
    fputc('\n', logFile);
    fflush(logFile);
}

static void findSelfDir(const char *argv0)
{
    char exe[1024];
    if (_cmdname(exe) && strchr(exe, '/')) {
        char *slash = strrchr(exe, '/');
        *slash = 0;
        snprintf(appDir, sizeof appDir, "%s", exe);
        return;
    }
    if (argv0 && strchr(argv0, '/')) {
        snprintf(appDir, sizeof appDir, "%s", argv0);
        char *slash = strrchr(appDir, '/');
        if (slash) {
            *slash = 0;
            return;
        }
    }
    snprintf(appDir, sizeof appDir, ".");
}

/* /apps/<pkg>/native -> /accounts/1000/appdata/<pkg>/data */
static void deriveHome(void)
{
    const char *apps = strstr(appDir, "/apps/");
    if (apps) {
        snprintf(homeDir, sizeof homeDir, "/accounts/1000/appdata/%.*s",
            (int)strcspn(apps + 6, "/"), apps + 6);
    } else {
        const char *home = getenv("HOME");
        snprintf(homeDir, sizeof homeDir, "%s", home && *home ? home : "/tmp");
    }
    char tmp[600];
    snprintf(tmp, sizeof tmp, "%s/tmp", homeDir);
    mkdir(tmp, 0755);
    snprintf(logPath, sizeof logPath, "%s/shell.log", homeDir);
}

/* ---- minimal HTTP client for the engine's local API --------------------- */

static int httpRequest(const char *method, const char *path, const char *body,
    char *out, size_t outSize, int connectRetries)
{
    int fd = -1;
    struct sockaddr_in address;
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_port = htons(ENGINE_PORT);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    for (int attempt = 0; attempt <= connectRetries; ++attempt) {
        fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0)
            return 0;
        if (connect(fd, (struct sockaddr *)&address, sizeof address) == 0)
            break;
        close(fd);
        fd = -1;
        if (attempt < connectRetries)
            usleep(250000);
    }
    if (fd < 0)
        return 0;

    static char request[512000];
    int length;
    if (body) {
        length = snprintf(request, sizeof request,
            "%s %s HTTP/1.0\r\nHost: 127.0.0.1\r\n"
            "Content-Type: application/x-www-form-urlencoded\r\n"
            "Content-Length: %d\r\n\r\n%s", method, path, (int)strlen(body), body);
    } else {
        length = snprintf(request, sizeof request,
            "%s %s HTTP/1.0\r\nHost: 127.0.0.1\r\n\r\n", method, path);
    }
    if (length <= 0 || (size_t)length >= sizeof request
        || send(fd, request, (size_t)length, 0) != length) {
        close(fd);
        return 0;
    }

    size_t used = 0;
    for (;;) {
        ssize_t count = recv(fd, out + used, outSize - 1 - used, 0);
        if (count <= 0)
            break;
        used += (size_t)count;
        if (used + 1 >= outSize)
            break;
    }
    out[used] = 0;
    close(fd);

    char *headerEnd = strstr(out, "\r\n\r\n");
    if (headerEnd)
        memmove(out, headerEnd + 4, strlen(headerEnd + 4) + 1);
    return 1;
}

/* Percent-encode text (form values); returns the encoded length. */
static size_t urlEncode(char *out, size_t outSize, const char *text)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t used = 0;
    if (!text)
        text = "";
    for (const unsigned char *p = (const unsigned char *)text; *p && used + 4 < outSize; ++p) {
        if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9')
            || *p == '-' || *p == '_' || *p == '.' || *p == '~') {
            out[used++] = (char)*p;
        } else {
            out[used++] = '%';
            out[used++] = hex[*p >> 4];
            out[used++] = hex[*p & 15];
        }
    }
    out[used] = 0;
    return used;
}

static int engineCall(const char *method, const char *id, const char *a1,
    const char *a2, const char *a3, const char *a4, char *out, size_t outSize)
{
    /* Values are already plain text (URLs, HTML, numbers): encode them.
     * The chrome HTML is ~60 KB raw (up to ~120 KB encoded), so the body
     * and encoded buffers are sized for it. */
    static char body[480000];
    static char encoded[480000];
    size_t used = 0;
    used += (size_t)snprintf(body + used, sizeof body - used,
        "method=%s&token=%s", method, ENGINE_TOKEN);
    if (id && *id)
        used += (size_t)snprintf(body + used, sizeof body - used, "&id=%s", id);
    const char *args[4] = { a1, a2, a3, a4 };
    for (int i = 0; i < 4; ++i) {
        if (!args[i])
            continue;
        urlEncode(encoded, sizeof encoded, args[i]);
        used += (size_t)snprintf(body + used, sizeof body - used,
            "&arg%d=%s", i + 1, encoded);
    }
    return httpRequest("POST", "/call", body, out, outSize, 0);
}

/* Fill and post the app window: a visible marker of which window is on
 * screen (the engine's views are child windows above it). */
static void fillWindow(screen_window_t window, int red, int green, int blue)
{
    screen_buffer_t buffer = NULL;
    screen_get_window_property_pv(window, SCREEN_PROPERTY_RENDER_BUFFERS, (void **)&buffer);
    if (!buffer)
        return;
    void *pixels = NULL;
    int stride = 0;
    int size[2] = { 0, 0 };
    screen_get_window_property_iv(window, SCREEN_PROPERTY_SIZE, size);
    screen_get_buffer_property_pv(buffer, SCREEN_PROPERTY_POINTER, &pixels);
    screen_get_buffer_property_iv(buffer, SCREEN_PROPERTY_STRIDE, &stride);
    if (!pixels || stride <= 0)
        return;
    for (int y = 0; y < size[1]; ++y) {
        unsigned char *row = (unsigned char *)pixels + (size_t)y * stride;
        for (int x = 0; x < size[0]; ++x) {
            row[x * 4 + 0] = (unsigned char)red;
            row[x * 4 + 1] = (unsigned char)green;
            row[x * 4 + 2] = (unsigned char)blue;
            row[x * 4 + 3] = 0xff;
        }
    }
    int dirty[4] = { 0, 0, size[0], size[1] };
    screen_post_window(window, buffer, 1, dirty, 0);
}

/* ---- runtime staging in RAM (/dev/shmem) -------------------------------- */

static int mkdirRecursive(const char *path, mode_t mode)
{
    char tmp[700];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; ++p) {
        if (*p != '/')
            continue;
        *p = 0;
        if (mkdir(tmp, mode) != 0 && errno != EEXIST)
            return -1;
        *p = '/';
    }
    if (mkdir(tmp, mode) != 0 && errno != EEXIST)
        return -1;
    return 0;
}

/* QNX /dev/shmem directories with no regular file directly or indirectly
 * inside cannot be stat'ed; a placeholder makes empty cache dirs usable. */
static void touchDir(const char *dir)
{
    char path[1024];
    snprintf(path, sizeof path, "%s/.keep", dir);
    FILE *file = fopen(path, "w");
    if (file)
        fclose(file);
}

static int removeTree(const char *path)
{
    struct stat st;
    if (lstat(path, &st) != 0)
        return 0;
    if (S_ISDIR(st.st_mode)) {
        DIR *dir = opendir(path);
        if (dir) {
            struct dirent *entry;
            while ((entry = readdir(dir)) != NULL) {
                if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
                    continue;
                char child[1024];
                snprintf(child, sizeof child, "%s/%s", path, entry->d_name);
                removeTree(child);
            }
            closedir(dir);
        }
        return rmdir(path);
    }
    return unlink(path);
}

static int copyFileContents(const char *src, const char *dst, mode_t mode)
{
    /* The installed package files (and earlier staged copies) can be
     * read-only; restore owner write on our staged file before overwriting
     * it (chmod on shmem regular files works; on directories it does not). */
    chmod(dst, 0755);
    FILE *in = fopen(src, "rb");
    if (!in) {
        logf_("stage: open %s failed: %s", src, strerror(errno));
        return -1;
    }
    FILE *out = fopen(dst, "wb");
    if (!out) {
        logf_("stage: create %s failed: %s", dst, strerror(errno));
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

/* Recursive copy in-process (apps cannot rely on executing /bin/sh under the
 * BB10 sandbox).  follow=1 dereferences symlinks (like cp -RL, needed for
 * the font repository and graphics directory); follow=0 preserves symlinks
 * (the staged engine's shared-library names are relative links). */
static int copyTree(const char *src, const char *dst, int follow)
{
    struct stat st;
    int result = follow ? stat(src, &st) : lstat(src, &st);
    if (result != 0) {
        logf_("stage: stat %s failed: %s", src, strerror(errno));
        return -1;
    }
    if (S_ISLNK(st.st_mode)) {
        char target[1024];
        ssize_t n = readlink(src, target, sizeof target - 1);
        if (n < 0) {
            logf_("stage: readlink %s failed: %s", src, strerror(errno));
            return -1;
        }
        target[n] = 0;
        unlink(dst);
        if (symlink(target, dst) != 0) {
            logf_("stage: symlink %s failed: %s", dst, strerror(errno));
            return -1;
        }
        return 0;
    }
    if (S_ISDIR(st.st_mode)) {
        if (mkdir(dst, 0755) != 0 && errno != EEXIST) {
            logf_("stage: mkdir %s failed: %s", dst, strerror(errno));
            return -1;
        }
        DIR *dir = opendir(src);
        if (!dir) {
            logf_("stage: opendir %s failed: %s", src, strerror(errno));
            return -1;
        }
        int ok = 0;
        struct dirent *entry;
        while ((entry = readdir(dir)) != NULL) {
            if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
                continue;
            char sp[1024], dp[1024];
            snprintf(sp, sizeof sp, "%s/%s", src, entry->d_name);
            snprintf(dp, sizeof dp, "%s/%s", dst, entry->d_name);
            if (copyTree(sp, dp, follow) != 0) {
                ok = -1;
                break;
            }
        }
        closedir(dir);
        return ok;
    }
    if (S_ISREG(st.st_mode))
        return copyFileContents(src, dst, st.st_mode);
    return 0;
}

static int readTrimmedFile(const char *path, char *out, size_t outSize)
{
    FILE *file = fopen(path, "r");
    if (!file)
        return -1;
    size_t count = fread(out, 1, outSize - 1, file);
    fclose(file);
    out[count] = 0;
    while (count > 0 && (out[count - 1] == '\n' || out[count - 1] == '\r'
            || out[count - 1] == ' ' || out[count - 1] == '\t')) {
        out[--count] = 0;
    }
    return (int)count;
}

/* The packaged fontconfig default points at desktop font paths; the device
 * keeps its fonts under /base/usr/fonts.  Write a config for the selected
 * font root and cache directory. */
static int writeFontConfigAt(const char *confPath, const char *fontRoot,
    const char *cacheDir)
{
    mkdir(cacheDir, 0755);
    FILE *file = fopen(confPath, "w");
    if (!file)
        return -1;
    fprintf(file,
        "<?xml version=\"1.0\"?>\n"
        "<!DOCTYPE fontconfig SYSTEM \"fonts.dtd\">\n"
        "<fontconfig>\n"
        "  <dir>%s</dir>\n"
        "  <dir>%s/dejavu</dir>\n"
        "  <dir>%s/monotype</dir>\n"
        "  <dir>%s/cbtf</dir>\n"
        "  <dir>%s/linked_fonts</dir>\n"
        "  <cachedir>%s</cachedir>\n"
        "</fontconfig>\n", fontRoot, fontRoot, fontRoot, fontRoot, fontRoot, cacheDir);
    fclose(file);
    setenv("FONTCONFIG_FILE", confPath, 1);
    return 0;
}

static void writeFontConfig(void)
{
    char cache[700], path[700];
    snprintf(cache, sizeof cache, "%s/fontconfig-cache", homeDir);
    snprintf(path, sizeof path, "%s/fonts.conf", homeDir);
    writeFontConfigAt(path, "/base/usr/fonts/font_repository", cache);
}

/* Stage the WPE runtime, fonts, graphics libraries and cache/log directories
 * in /dev/shmem (RAM; /tmp on this OS image is root-owned and not writable
 * by the app uid).  The kernel has repeatedly faulted in
 * vm_pageio while the app paged its 100 MB runtime and caches from eMMC;
 * an mmap'd file in /dev/shmem is RAM-backed.  The marker STAGE_ID (written
 * by stage-engine.sh at build time) lets relaunches reuse the staged tree. */
static void flatLibName(const char *name, char *out, size_t outSize)
{
    snprintf(out, outSize, "%s", name);
    char *so = strstr(out, ".so.");
    if (!so)
        return;
    char *version = so + 4;
    char *dot = strchr(version, '.');
    if (dot)
        *dot = 0;
}

/* Stage the WPE runtime as flat files in the RAM-backed /dev/shmem.
 * The app uid can create files in /dev/shmem/var (and its existing tmp
 * directory) but cannot mkdir in /dev/shmem, so all files live directly
 * in those two directories:
 *   var      : engine binary, WPEWebProcess/WPENetworkProcess, ICU data,
 *              injected bundle, ca bundle, shared libraries under SONAMEs
 *   var/tmp  : GIO module (kept apart so GIO does not scan the bundle)
 * Fonts, graphics drivers and caches stay on their packaged paths for now.
 * STAGE_ID (from stage-engine.sh) lets relaunches reuse a matching stage. */
static void prepareRuntime(void)
{
    char srcIdPath[700], srcId[160] = "", dstId[160] = "";
    char marker[700], fontsConf[700], cacheDir[700];
    char src[1000], dst[1000], engineSrc[700], engineDst[900];

    snprintf(srcIdPath, sizeof srcIdPath, "%s/engine/STAGE_ID", appDir);
    if (readTrimmedFile(srcIdPath, srcId, sizeof srcId) <= 0)
        snprintf(srcId, sizeof srcId, "unversioned");
    snprintf(marker, sizeof marker, "%s/brochure-stage.id", runtimeRoot);
    readTrimmedFile(marker, dstId, sizeof dstId);
    snprintf(engineDst, sizeof engineDst, "%s/brochure-engine", runtimeRoot);

    int candidate = 0;
    if (strcmp(srcId, dstId) == 0
        && access(engineDst, X_OK) == 0
        && access("/dev/shmem/var/libWPEWebKit-2.0.so.1", R_OK) == 0
        && access("/dev/shmem/var/icudt76l.dat", R_OK) == 0
        && access("/dev/shmem/var/WPEWebProcess", X_OK) == 0
        && access("/dev/shmem/var/WPENetworkProcess", X_OK) == 0
        && access("/dev/shmem/var/libWPEInjectedBundle.so", R_OK) == 0
        && access("/dev/shmem/var/tmp/libgioopenssl.so", R_OK) == 0) {
        candidate = 1;
    } else {
        logf_("staging runtime in %s (id=%s)", runtimeRoot, srcId);
        int ok = 1;
        snprintf(engineSrc, sizeof engineSrc, "%s/engine/bb10-engine", appDir);
        if (ok && copyFileContents(engineSrc, engineDst, 0755) != 0) {
            logf_("stage: engine copy failed");
            ok = 0;
        }
        if (ok) {
            snprintf(src, sizeof src, "%s/engine/libexec/wpe-webkit-2.0/WPEWebProcess", appDir);
            snprintf(dst, sizeof dst, "%s/WPEWebProcess", runtimeRoot);
            if (copyFileContents(src, dst, 0755) != 0) { logf_("stage: WPEWebProcess copy failed"); ok = 0; }
        }
        if (ok) {
            snprintf(src, sizeof src, "%s/engine/libexec/wpe-webkit-2.0/WPENetworkProcess", appDir);
            snprintf(dst, sizeof dst, "%s/WPENetworkProcess", runtimeRoot);
            if (copyFileContents(src, dst, 0755) != 0) { logf_("stage: WPENetworkProcess copy failed"); ok = 0; }
        }
        if (ok) {
            snprintf(src, sizeof src, "%s/engine/lib/wpe-webkit-2.0/injected-bundle/libWPEInjectedBundle.so", appDir);
            snprintf(dst, sizeof dst, "%s/libWPEInjectedBundle.so", runtimeRoot);
            if (copyFileContents(src, dst, 0755) != 0) { logf_("stage: injected bundle copy failed"); ok = 0; }
        }
        if (ok) {
            snprintf(src, sizeof src, "%s/engine/share/icu/icudt76l.dat", appDir);
            snprintf(dst, sizeof dst, "%s/icudt76l.dat", runtimeRoot);
            if (copyFileContents(src, dst, 0644) != 0) { logf_("stage: ICU data copy failed"); ok = 0; }
        }
        if (ok) {
            snprintf(src, sizeof src, "%s/engine/etc/ssl/certs/ca-certificates.crt", appDir);
            snprintf(dst, sizeof dst, "%s/ca-certificates.crt", runtimeRoot);
            if (copyFileContents(src, dst, 0644) != 0) { logf_("stage: CA bundle copy failed"); ok = 0; }
        }
        if (ok) {
            snprintf(src, sizeof src, "%s/engine/lib/gio/modules/libgioopenssl.so", appDir);
            snprintf(dst, sizeof dst, "%s/libgioopenssl.so", runtimeAux);
            if (copyFileContents(src, dst, 0755) != 0) { logf_("stage: GIO module copy failed"); ok = 0; }
        }
        if (ok) {
            snprintf(src, sizeof src, "%s/engine/lib", appDir);
            DIR *dir = opendir(src);
            if (!dir) {
                logf_("stage: opendir %s failed: %s", src, strerror(errno));
                ok = 0;
            } else {
                struct dirent *entry;
                while ((entry = readdir(dir)) != NULL) {
                    if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
                        continue;
                    char file[1200];
                    snprintf(file, sizeof file, "%s/%s", src, entry->d_name);
                    struct stat st;
                    if (lstat(file, &st) != 0 || !S_ISREG(st.st_mode))
                        continue;
                    char flat[256];
                    flatLibName(entry->d_name, flat, sizeof flat);
                    snprintf(dst, sizeof dst, "%s/%s", runtimeRoot, flat);
                    if (copyFileContents(file, dst, st.st_mode) != 0) {
                        logf_("stage: library copy failed: %s", entry->d_name);
                        ok = 0;
                        break;
                    }
                }
                closedir(dir);
            }
        }
        if (ok) {
            FILE *file = fopen(marker, "w");
            if (file) {
                fprintf(file, "%s\n", srcId);
                fclose(file);
            } else {
                logf_("stage: marker write failed: %s", strerror(errno));
                ok = 0;
            }
        }
        if (ok)
            candidate = 1;
    }

done:
    if (candidate) {
        snprintf(cacheDir, sizeof cacheDir, "%s/fontconfig-cache", homeDir);
        snprintf(fontsConf, sizeof fontsConf, "%s/fonts.conf", homeDir);
        if (writeFontConfigAt(fontsConf, "/base/usr/fonts/font_repository", cacheDir) == 0)
            stageReady = 1;
        else
            stageReady = 0;
    } else {
        stageReady = 0;
        writeFontConfig();
    }
    logf_("runtime stage ready=%d", stageReady);
}

static void setEnv(const char *name, const char *format, const char *value)
{
    char buffer[1024];
    snprintf(buffer, sizeof buffer, format, value);
    setenv(name, buffer, 1);
}

/* ---- engine process ----------------------------------------------------- */

static void startEngine(void)
{
    char linkPath[700];
    char eglDir[700];
    char libraryPath[1200];
    char enginePath[700];
    char engineLog[700];

    if (stageReady) {
        /* Flat RAM stage in /dev/shmem/var (+ var/tmp for the GIO module);
         * libEGL/libGLESv2 .so.2 shims live in the existing eMMC dir. */
        snprintf(eglDir, sizeof eglDir, "%s/.bb10lib", homeDir);
        mkdir(eglDir, 0755);
        snprintf(linkPath, sizeof linkPath, "%s/libEGL.so.2", eglDir);
        unlink(linkPath);
        symlink("/base/usr/lib/libEGL.so.1", linkPath);
        snprintf(linkPath, sizeof linkPath, "%s/libGLESv2.so.2", eglDir);
        unlink(linkPath);
        symlink("/base/usr/lib/libGLESv2.so.1", linkPath);
        snprintf(libraryPath, sizeof libraryPath,
            "%s:%s:/base/usr/lib:/lib", runtimeRoot, eglDir);
        setenv("LD_LIBRARY_PATH", libraryPath, 1);
        setEnv("GIO_EXTRA_MODULES", "%s", runtimeAux);
        setEnv("SSL_CERT_FILE", "%s/ca-certificates.crt", runtimeRoot);
        setEnv("WEBKIT_EXEC_PATH", "%s", runtimeRoot);
        setEnv("WEBKIT_INJECTED_BUNDLE_PATH", "%s", runtimeRoot);
        setEnv("ICU_DATA", "%s", runtimeRoot);
        setenv("HOME", homeDir, 1);
        setEnv("TMPDIR", "%s/tmp", homeDir);
        mkdir(homeDir, 0755);
        snprintf(eglDir, sizeof eglDir, "%s/.cache", homeDir);
        mkdir(eglDir, 0755);
        setenv("XDG_CACHE_HOME", eglDir, 1);
        snprintf(eglDir, sizeof eglDir, "%s/.local", homeDir);
        mkdir(eglDir, 0755);
        snprintf(eglDir, sizeof eglDir, "%s/.local/share", homeDir);
        mkdir(eglDir, 0755);
        setenv("XDG_DATA_HOME", eglDir, 1);
        snprintf(eglDir, sizeof eglDir, "%s/.config", homeDir);
        mkdir(eglDir, 0755);
        setenv("XDG_CONFIG_HOME", eglDir, 1);
        if (!getenv("GRAPHICS_ROOT")) {
            setenv("GRAPHICS_ROOT", "/base/usr/lib/graphics/msm8960", 1);
            setenv("ADRENO", "A225", 1);
        }
        snprintf(enginePath, sizeof enginePath, "%s/brochure-engine", runtimeRoot);
        snprintf(engineLog, sizeof engineLog, "%s/brochure-engine.log", runtimeRoot);
    } else {
        /* Fallback: original package paths (eMMC). */
        /* The engine needs libEGL.so.2/libGLESv2.so.2; the device ships .so.1. */
        snprintf(eglDir, sizeof eglDir, "%s/.bb10lib", homeDir);
        mkdir(eglDir, 0755);
        snprintf(linkPath, sizeof linkPath, "%s/libEGL.so.2", eglDir);
        unlink(linkPath);
        symlink("/base/usr/lib/libEGL.so.1", linkPath);
        snprintf(linkPath, sizeof linkPath, "%s/libGLESv2.so.2", eglDir);
        unlink(linkPath);
        symlink("/base/usr/lib/libGLESv2.so.1", linkPath);
        snprintf(libraryPath, sizeof libraryPath,
            "%s:%s/engine/lib:/base/usr/lib:/lib", eglDir, appDir);
        setenv("LD_LIBRARY_PATH", libraryPath, 1);
        setEnv("GIO_EXTRA_MODULES", "%s/engine/lib/gio/modules", appDir);
        setEnv("SSL_CERT_FILE", "%s/engine/etc/ssl/certs/ca-certificates.crt", appDir);
        setEnv("WEBKIT_EXEC_PATH", "%s/engine/libexec/wpe-webkit-2.0", appDir);
        setEnv("WEBKIT_INJECTED_BUNDLE_PATH", "%s/engine/lib/wpe-webkit-2.0/injected-bundle", appDir);
        setEnv("ICU_DATA", "%s/engine/share/icu", appDir);
        setenv("HOME", homeDir, 1);
        setEnv("TMPDIR", "%s/tmp", homeDir);
        if (!getenv("GRAPHICS_ROOT")) {
            setenv("GRAPHICS_ROOT", "/base/usr/lib/graphics/msm8960", 1);
            setenv("ADRENO", "A225", 1);
        }
        snprintf(enginePath, sizeof enginePath, "%s/engine/bb10-engine", appDir);
        snprintf(engineLog, sizeof engineLog, "%s/engine.log", homeDir);
    }
    setenv("LANG", "en_US.UTF-8", 1);
    setenv("LC_ALL", "en_US.UTF-8", 1);
    /* Shared-memory presentation (no direct GPU window sharing). */
    setenv("BB10_NO_DIRECT", "1", 1);
    char number[32];
    snprintf(number, sizeof number, "%d", ENGINE_PORT);
    setenv("BB10_ENGINE_PORT", number, 1);
    setenv("BB10_ENGINE_TOKEN", ENGINE_TOKEN, 1);
    snprintf(number, sizeof number, "%d", INPUT_PORT);
    setenv("BB10_INPUT_PORT", number, 1);
    /* No automatic WebProcess restarts: they are the churn that has
     * preceded kernel resets on this phone. */
    setenv("BB10_ENGINE_AUTO_RESTART", "0", 1);

    pid_t pid = fork();
    if (pid == 0) {
        int fd = open(engineLog, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (fd >= 0) {
            dup2(fd, 1);
            dup2(fd, 2);
            close(fd);
        }
        execl(enginePath, enginePath, (char *)NULL);
        _exit(127);
    }
    enginePid = pid;
    logf_("engine started pid=%d path=%s stage=%d", (int)pid, enginePath, stageReady);
}

/* ---- browser setup ------------------------------------------------------ */

static char startUrl[1024];

static void readStartUrl(void)
{
    char path[600];
    snprintf(path, sizeof path, "%s/start-url.txt", homeDir);
    FILE *file = fopen(path, "r");
    if (!file)
        return;
    if (fgets(startUrl, sizeof startUrl, file)) {
        size_t length = strlen(startUrl);
        while (length && (startUrl[length - 1] == '\n' || startUrl[length - 1] == '\r'))
            startUrl[--length] = 0;
    }
    fclose(file);
}

static char chromeViewId[16];

static void createChromeView(void)
{
    char response[8192];
    char body[256];
    snprintf(body, sizeof body, "method=create&group=%s&token=%s", BROWSER_GROUP, ENGINE_TOKEN);
    if (!httpRequest("POST", "/call", body, response, sizeof response, 0)) {
        logf_("create chrome view failed: no response");
        return;
    }
    snprintf(chromeViewId, sizeof chromeViewId, "%d", atoi(response));
    logf_("chrome view id=%s", chromeViewId);

    char sw[24], sh[24];
    snprintf(sw, sizeof sw, "%d", screenWidth);
    snprintf(sh, sizeof sh, "%d", screenHeight);
    engineCall("setGeometry", chromeViewId, "0", "0", sw, sh, response, sizeof response);
    engineCall("setZOrder", chromeViewId, "1", NULL, NULL, NULL, response, sizeof response);
    engineCall("setVisible", chromeViewId, "true", NULL, NULL, NULL, response, sizeof response);
}

static void loadChrome(void)
{
    char path[600];
    snprintf(path, sizeof path, "%s/assets/chrome/index.html", appDir);
    FILE *file = fopen(path, "r");
    if (!file) {
        logf_("chrome html missing: %s", path);
        return;
    }
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    fseek(file, 0, SEEK_SET);
    char *html = malloc((size_t)size + 1);
    if (!html) {
        fclose(file);
        return;
    }
    if (fread(html, 1, (size_t)size, file) != (size_t)size)
        logf_("chrome html short read");
    html[size] = 0;
    fclose(file);

    /* The document's base URI is the engine itself, so the chrome's
     * fetch('/call') is same-origin.  Its settings travel in the query. */
    char encodedStart[3 * sizeof startUrl];
    urlEncode(encodedStart, sizeof encodedStart, startUrl);
    char base[1400];
    snprintf(base, sizeof base, "http://127.0.0.1:%d/?token=%s&group=%s&start=%s&w=%d&h=%d&du=%d",
        ENGINE_PORT, ENGINE_TOKEN, BROWSER_GROUP, encodedStart,
        screenWidth, screenHeight, pxPerDu);

    char response[8192];
    if (!engineCall("loadHtml", chromeViewId, html, base, NULL, NULL, response, sizeof response))
        logf_("chrome load failed");
    else
        logf_("chrome loaded base=%s", base);
    free(html);
}

/* ---- virtual keyboard --------------------------------------------------- */

static void sendEngineInput(const char *packet)
{
    if (inputSocket >= 0)
        sendto(inputSocket, packet, strlen(packet), 0,
            (struct sockaddr *)&inputAddress, sizeof inputAddress);
}

static void onSignal(int signal)
{
    logf_("signal %d received, stopping engine", signal);
    if (enginePid > 0) {
        kill(enginePid, SIGTERM);
        /* Let the engine close its port and stop its children before the
         * lock is released, so a takeover launch can bind cleanly. */
        int status = 0;
        for (int i = 0; i < 60; ++i) {
            if (waitpid(enginePid, &status, WNOHANG) == enginePid)
                break;
            usleep(50000);
        }
    }
    _exit(0);
}

/* One instance per device, but a launch while an instance is still alive is
 * a normal user action (tapping the icon while the app sits in the
 * background or active-frames view): take over from the old instance
 * instead of exiting without a window, which makes the icon look dead. */
static int tryLockFd(int fd)
{
    struct flock lock;
    memset(&lock, 0, sizeof lock);
    lock.l_type = F_WRLCK;
    lock.l_whence = SEEK_SET;
    return fcntl(fd, F_SETLK, &lock) == 0;
}

static void writeLockPid(int fd)
{
    char text[32];
    int length = snprintf(text, sizeof text, "%d\n", (int)getpid());
    ftruncate(fd, 0);
    lseek(fd, 0, SEEK_SET);
    if (length > 0)
        write(fd, text, (size_t)length);
}

static pid_t readLockPid(int fd)
{
    char text[64];
    lseek(fd, 0, SEEK_SET);
    ssize_t count = read(fd, text, sizeof text - 1);
    if (count <= 0)
        return 0;
    text[count] = 0;
    return (pid_t)atoi(text);
}

/* Only signal a process that really is a Brochure instance: the pid could
 * be stale and reused after an unclean exit. */
static int isBrochureProcess(pid_t pid)
{
    if (pid <= 0)
        return 0;
    char path[64];
    snprintf(path, sizeof path, "/proc/%d/cmdline", (int)pid);
    FILE *file = fopen(path, "r");
    if (!file)
        return 0;
    char text[512];
    size_t count = fread(text, 1, sizeof text - 1, file);
    fclose(file);
    text[count] = 0;
    return strstr(text, "brochure") != NULL;
}

static int acquireSingleInstanceLock(void)
{
    char path[600];
    snprintf(path, sizeof path, "%s/brochure.lock", homeDir);
    int fd = open(path, O_RDWR | O_CREAT, 0644);
    if (fd < 0)
        return 1;
    if (tryLockFd(fd)) {
        writeLockPid(fd);
        return 1; /* the fd stays open for the process lifetime */
    }
    pid_t old = readLockPid(fd);
    if (old > 0 && old != getpid() && isBrochureProcess(old)) {
        logf_("taking over from running instance pid=%d", (int)old);
        kill(old, SIGTERM);
    } else {
        logf_("lock held by pid=%d (stale or unknown); waiting", (int)old);
    }
    for (int i = 0; i < 120; ++i) {
        if (tryLockFd(fd)) {
            writeLockPid(fd);
            return 1;
        }
        usleep(100000);
    }
    logf_("could not acquire instance lock");
    close(fd);
    return 0;
}

/* Query the actual panel size and density (design unit = ~0.693 mm) so the
 * chrome scales to every BB10 phone (720x720 Classic 8 px/du, Q10 9,
 * Z10 10, Passport 12, Z30/Z3 8, 540x960 Z3 etc). */
static void queryDisplay(screen_context_t context)
{
    int count = 0;
    if (screen_get_context_property_iv(context, SCREEN_PROPERTY_DISPLAY_COUNT, &count) != 0
        || count <= 0)
        return;
    screen_display_t *displays = calloc((size_t)count, sizeof(screen_display_t));
    if (!displays)
        return;
    if (screen_get_context_property_pv(context, SCREEN_PROPERTY_DISPLAYS,
            (void **)displays) == 0) {
        int size[2] = { 0, 0 };
        int physical[2] = { 0, 0 };
        screen_get_display_property_iv(displays[0], SCREEN_PROPERTY_SIZE, size);
        screen_get_display_property_iv(displays[0], SCREEN_PROPERTY_PHYSICAL_SIZE, physical);
        if (size[0] > 0 && size[1] > 0) {
            screenWidth = size[0];
            screenHeight = size[1];
        }
        int unit = 0;
        if (size[0] > 0 && physical[0] > 0)
            unit = (int)((double)size[0] * 0.693 / (double)physical[0] + 0.5);
        if (unit < 4 || unit > 32)
            unit = (int)((double)screenWidth / 90.0 + 0.5);
        if (unit < 4)
            unit = 4;
        pxPerDu = unit;
    }
    free(displays);
}

int main(int argc, char **argv)
{
    (void)argc;
    findSelfDir(argv[0]);
    deriveHome();
    if (!acquireSingleInstanceLock()) {
        logf_("another instance is running; exiting");
        return 0;
    }
    readStartUrl();
    logf_("== brochure start dir=%s home=%s start=%s", appDir, homeDir, startUrl);

    signal(SIGTERM, onSignal);
    signal(SIGINT, onSignal);

    screen_context_t context = NULL;
    if (screen_create_context(&context, SCREEN_APPLICATION_CONTEXT) != 0) {
        logf_("screen context failed: %s", strerror(errno));
        return 1;
    }
    queryDisplay(context);
    logf_("display %dx%d du=%d", screenWidth, screenHeight, pxPerDu);
    screen_window_t window = NULL;
    if (screen_create_window_type(&window, context, SCREEN_APPLICATION_WINDOW) != 0) {
        logf_("app window failed: %s", strerror(errno));
        return 1;
    }
    if (screen_create_window_group(window, BROWSER_GROUP) != 0)
        logf_("group exists: %s", strerror(errno));
    int size[2] = { screenWidth, screenHeight };
    int format = SCREEN_FORMAT_RGBA8888;
    int usage = SCREEN_USAGE_WRITE;
    int zorder = 0;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_SIZE, size);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_FORMAT, &format);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_USAGE, &usage);
    screen_set_window_property_iv(window, SCREEN_PROPERTY_ZORDER, &zorder);
    screen_create_window_buffers(window, 1);
    /* A visible backdrop of our own: if the panel shows this colour, the
     * app window is on top; if it shows the chrome, child windows win. */
    {
        screen_buffer_t buffer = NULL;
        screen_get_window_property_pv(window, SCREEN_PROPERTY_RENDER_BUFFERS, (void **)&buffer);
        void *pixels = NULL;
        int stride = 0;
        screen_get_buffer_property_pv(buffer, SCREEN_PROPERTY_POINTER, &pixels);
        screen_get_buffer_property_iv(buffer, SCREEN_PROPERTY_STRIDE, &stride);
        if (pixels && stride > 0) {
            for (int y = 0; y < screenHeight; ++y) {
                unsigned char *row = (unsigned char *)pixels + (size_t)y * stride;
                for (int x = 0; x < screenWidth; ++x) {
                    row[x * 4 + 0] = 0x30;
                    row[x * 4 + 1] = 0x30;
                    row[x * 4 + 2] = 0x30;
                    row[x * 4 + 3] = 0xff;
                }
            }
            int dirty[4] = { 0, 0, screenWidth, screenHeight };
            screen_post_window(window, buffer, 1, dirty, 0);
            logf_("app window posted #303030");
        }
    }
    int visible = 1;
    screen_set_window_property_iv(window, SCREEN_PROPERTY_VISIBLE, &visible);
    fillWindow(window, 0x30, 0x30, 0x30);

    if (bps_initialize() != BPS_SUCCESS) {
        logf_("bps_initialize failed");
        return 1;
    }
    if (screen_request_events(context) != BPS_SUCCESS)
        logf_("screen_request_events failed: %s", strerror(errno));
    int screenDomain = screen_get_domain();

    /* The engine's virtual-keyboard requests arrive here. */
    int vkbSocket = socket(AF_INET, SOCK_DGRAM, 0);
    if (vkbSocket >= 0) {
        struct sockaddr_in address;
        memset(&address, 0, sizeof address);
        address.sin_family = AF_INET;
        address.sin_port = htons(VKB_PORT);
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (bind(vkbSocket, (struct sockaddr *)&address, sizeof address) != 0)
            logf_("vkb bind failed: %s", strerror(errno));
        fcntl(vkbSocket, F_SETFL, fcntl(vkbSocket, F_GETFL) | O_NONBLOCK);
    }

    inputSocket = socket(AF_INET, SOCK_DGRAM, 0);
    memset(&inputAddress, 0, sizeof inputAddress);
    inputAddress.sin_family = AF_INET;
    inputAddress.sin_port = htons(INPUT_PORT);
    inputAddress.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if (virtualkeyboard_request_events(0) != BPS_SUCCESS)
        logf_("vkb events unavailable");

    prepareRuntime();
    startEngine();
    char response[8192];
    int healthOk = httpRequest("GET", "/health", NULL, response, sizeof response, 120);
    if (!healthOk && stageReady) {
        logf_("staged engine failed to become ready; falling back to packaged runtime");
        stageReady = 0;
        startEngine();
        healthOk = httpRequest("GET", "/health", NULL, response, sizeof response, 120);
    }
    if (!healthOk) {
        logf_("engine never became ready");
        return 1;
    }
    logf_("engine ready");
    createChromeView();
    loadChrome();

    for (;;) {
        if (vkbSocket >= 0) {
            char buffer[64];
            ssize_t length;
            while ((length = recv(vkbSocket, buffer, sizeof buffer - 1, 0)) > 0) {
                buffer[length] = 0;
                if (buffer[0] == 'V') {
                    int show = atoi(buffer + 1) != 0;
                    logf_("vkb %s", show ? "show" : "hide");
                    if (show)
                        virtualkeyboard_show();
                    else
                        virtualkeyboard_hide();
                }
            }
        }

        int childStatus = 0;
        if (enginePid > 0 && waitpid(enginePid, &childStatus, WNOHANG) == enginePid) {
            logf_("engine exited status=0x%x", childStatus);
            enginePid = -1;
        }

        bps_event_t *event = NULL;
        if (bps_get_event(&event, 50) != BPS_SUCCESS || !event)
            continue;
        int domain = bps_event_get_domain(event);
        int code = bps_event_get_code(event);
        if (domain != screenDomain || code != BPS_SCREEN_EVENT)
            logf_("bps event domain=%d code=%d", domain, code);
        if (domain == screenDomain && code == BPS_SCREEN_EVENT) {
            screen_event_t screenEvent = screen_event_get_event(event);
            int type = 0;
            screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_TYPE, &type);
            if (type == SCREEN_EVENT_KEYBOARD) {
                int flags = 0, sym = 0, cap = 0, scan = 0, mods = 0;
                screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_KEY_FLAGS, &flags);
                screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_KEY_SYM, &sym);
                screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_KEY_CAP, &cap);
                screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_KEY_SCAN, &scan);
                screen_get_event_property_iv(screenEvent, SCREEN_PROPERTY_KEY_MODIFIERS, &mods);
                char packet[64];
                snprintf(packet, sizeof packet, "K %d %d %d %d",
                    (flags & SCREEN_FLAG_KEY_DOWN) != 0 ? 1 : 0, scan, sym ? sym : cap, mods);
                sendEngineInput(packet);
            }
        }
    }
    return 0;
}
