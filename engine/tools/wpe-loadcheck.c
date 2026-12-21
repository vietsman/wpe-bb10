/*
 * Runtime preflight for the BB10 WPE deployment.
 *
 * Links the same shared libraries the engine needs and runs their
 * constructors.  If a library's executable mapping was refused once by the
 * QNX loader (pathtrust / "poisoned" path), loading it crashes or fails; the
 * engine would then die before main() with a SIGSEGV inside ldqnx.  Running
 * this first turns that into a clear error.
 */
#include <stdio.h>

#include <gio/gio.h>
#include <libsoup/soup.h>
#include <wpe/webkit.h>

int main(void)
{
    printf("loadcheck: webkit %u.%u.%u soup %u.%u.%u glib %u.%u.%u\n",
        webkit_get_major_version(), webkit_get_minor_version(), webkit_get_micro_version(),
        soup_get_major_version(), soup_get_minor_version(), soup_get_micro_version(),
        glib_major_version, glib_minor_version, glib_micro_version);
    fflush(stdout);

    /* Touch the pieces the engine relies on at startup. */
    GSettingsSchemaSource* source = g_settings_schema_source_get_default();
    (void)source;

    return 0;
}
