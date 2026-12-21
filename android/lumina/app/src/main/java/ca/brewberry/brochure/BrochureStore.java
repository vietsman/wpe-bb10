package ca.brewberry.brochure;

import android.content.ContentValues;
import android.content.Context;
import android.database.Cursor;
import android.database.sqlite.SQLiteDatabase;
import android.database.sqlite.SQLiteOpenHelper;

import org.json.JSONArray;
import org.json.JSONObject;

/**
 * Small persistent store for Brochure: bookmarks, history and settings.
 *
 * Everything the chrome UI needs to survive a restart lives here.  The
 * database is private to the app.
 */
public class BrochureStore extends SQLiteOpenHelper {

    private static final String DB_NAME = "brochure.db";
    private static final int DB_VERSION = 2;

    /** Settings that have a non-empty default value. */
    private static final String[][] DEFAULT_SETTINGS = {
            { "search_engine", "google" },
            { "homepage", "" },
            { "save_history", "true" },
            { "pause_tabs", "true" },
    };

    public BrochureStore(Context context) {
        super(context, DB_NAME, null, DB_VERSION);
    }

    @Override
    public void onCreate(SQLiteDatabase db) {
        db.execSQL("CREATE TABLE bookmarks ("
                + "url TEXT PRIMARY KEY,"
                + "title TEXT NOT NULL DEFAULT '',"
                + "tags TEXT NOT NULL DEFAULT '',"
                + "created INTEGER NOT NULL)");
        db.execSQL("CREATE TABLE history ("
                + "id INTEGER PRIMARY KEY AUTOINCREMENT,"
                + "url TEXT NOT NULL,"
                + "title TEXT NOT NULL DEFAULT '',"
                + "visited INTEGER NOT NULL)");
        db.execSQL("CREATE INDEX history_visited ON history (visited)");
        db.execSQL("CREATE TABLE settings ("
                + "key TEXT PRIMARY KEY,"
                + "value TEXT NOT NULL)");
    }

    @Override
    public void onUpgrade(SQLiteDatabase db, int oldVersion, int newVersion) {
        // Version 2: bookmark tags.
        if (oldVersion < 2)
            db.execSQL("ALTER TABLE bookmarks ADD COLUMN tags TEXT NOT NULL DEFAULT ''");
    }

    // ------------------------------------------------------------ settings

    public String getSetting(String key) {
        String value = null;
        Cursor cursor = getReadableDatabase().rawQuery(
                "SELECT value FROM settings WHERE key = ?", new String[] { key });
        if (cursor.moveToFirst())
            value = cursor.getString(0);
        cursor.close();
        if (value != null)
            return value;
        for (String[] entry : DEFAULT_SETTINGS)
            if (entry[0].equals(key))
                return entry[1];
        return "";
    }

    public boolean getSettingBoolean(String key) {
        return "true".equals(getSetting(key));
    }

    public void setSetting(String key, String value) {
        ContentValues values = new ContentValues();
        values.put("key", key);
        values.put("value", value == null ? "" : value);
        getWritableDatabase().insertWithOnConflict(
                "settings", null, values, SQLiteDatabase.CONFLICT_REPLACE);
    }

    public String settingsJson() {
        JSONObject result = new JSONObject();
        try {
            for (String[] entry : DEFAULT_SETTINGS)
                result.put(entry[0], getSetting(entry[0]));
            Cursor cursor = getReadableDatabase().rawQuery(
                    "SELECT key, value FROM settings", null);
            while (cursor.moveToNext())
                result.put(cursor.getString(0), cursor.getString(1));
            cursor.close();
        } catch (Exception e) {
            // org.json only throws on non-string values; nothing to do.
        }
        return result.toString();
    }

    // ----------------------------------------------------------- bookmarks

    public boolean isBookmarked(String url) {
        Cursor cursor = getReadableDatabase().rawQuery(
                "SELECT 1 FROM bookmarks WHERE url = ?", new String[] { url });
        boolean found = cursor.moveToFirst();
        cursor.close();
        return found;
    }

    public void addBookmark(String url, String title, String tags) {
        if (url == null || url.isEmpty())
            return;
        ContentValues values = new ContentValues();
        values.put("url", url);
        values.put("title", title == null ? "" : title);
        values.put("tags", tags == null ? "" : tags);
        values.put("created", System.currentTimeMillis());
        getWritableDatabase().insertWithOnConflict(
                "bookmarks", null, values, SQLiteDatabase.CONFLICT_REPLACE);
    }

    public void removeBookmark(String url) {
        getWritableDatabase().delete("bookmarks", "url = ?", new String[] { url });
    }

    public String bookmarksJson() {
        JSONArray result = new JSONArray();
        Cursor cursor = getReadableDatabase().rawQuery(
                "SELECT url, title, tags FROM bookmarks ORDER BY created DESC", null);
        try {
            while (cursor.moveToNext()) {
                JSONObject entry = new JSONObject();
                entry.put("url", cursor.getString(0));
                entry.put("title", cursor.getString(1));
                entry.put("tags", cursor.getString(2));
                result.put(entry);
            }
        } catch (Exception e) {
            // Unreachable for string values.
        }
        cursor.close();
        return result.toString();
    }

    // ------------------------------------------------------------- history

    public void recordVisit(String url, String title) {
        if (url == null || url.isEmpty())
            return;
        ContentValues values = new ContentValues();
        values.put("url", url);
        values.put("title", title == null ? "" : title);
        values.put("visited", System.currentTimeMillis());
        getWritableDatabase().insert("history", null, values);
        // Keep the history bounded like the stock browser's retention.
        getWritableDatabase().execSQL(
                "DELETE FROM history WHERE id NOT IN "
                        + "(SELECT id FROM history ORDER BY visited DESC LIMIT 2000)");
    }

    public String historyJson(int limit) {
        JSONArray result = new JSONArray();
        Cursor cursor = getReadableDatabase().rawQuery(
                "SELECT id, url, title, visited FROM history ORDER BY visited DESC LIMIT "
                        + Math.max(1, limit), null);
        try {
            while (cursor.moveToNext()) {
                JSONObject entry = new JSONObject();
                entry.put("id", cursor.getLong(0));
                entry.put("url", cursor.getString(1));
                entry.put("title", cursor.getString(2));
                entry.put("visited", cursor.getLong(3));
                result.put(entry);
            }
        } catch (Exception e) {
            // Unreachable for primitive values.
        }
        cursor.close();
        return result.toString();
    }

    public void deleteHistory(long id) {
        getWritableDatabase().delete("history", "id = ?", new String[] { String.valueOf(id) });
    }

    public void deleteHistoryUrl(String url) {
        if (url == null || url.isEmpty())
            return;
        getWritableDatabase().delete("history", "url = ?", new String[] { url });
    }

    public void clearHistory() {
        getWritableDatabase().delete("history", null, null);
    }

    /**
     * Recently visited sites for the new tab page, one entry per URL, most
     * recent first - what the stock browser's new tab page shows.
     */
    public String recentJson(int limit) {
        JSONArray result = new JSONArray();
        Cursor cursor = getReadableDatabase().rawQuery(
                "SELECT url, title, MAX(visited) AS last FROM history "
                        + "GROUP BY url ORDER BY last DESC LIMIT " + Math.max(1, limit),
                null);
        try {
            while (cursor.moveToNext()) {
                JSONObject entry = new JSONObject();
                entry.put("url", cursor.getString(0));
                entry.put("title", cursor.getString(1));
                entry.put("visited", cursor.getLong(2));
                result.put(entry);
            }
        } catch (Exception e) {
            // Unreachable for primitive values.
        }
        cursor.close();
        return result.toString();
    }

    /**
     * Most visited / most recent sites for the start page, one entry per URL.
     */
    public String frecentJson(int limit) {
        JSONArray result = new JSONArray();
        Cursor cursor = getReadableDatabase().rawQuery(
                "SELECT url, title, MAX(visited) AS last, COUNT(*) AS hits FROM history "
                        + "GROUP BY url ORDER BY hits DESC, last DESC LIMIT " + Math.max(1, limit),
                null);
        try {
            while (cursor.moveToNext()) {
                JSONObject entry = new JSONObject();
                entry.put("url", cursor.getString(0));
                entry.put("title", cursor.getString(1));
                entry.put("visited", cursor.getLong(2));
                result.put(entry);
            }
        } catch (Exception e) {
            // Unreachable for primitive values.
        }
        cursor.close();
        return result.toString();
    }
}
