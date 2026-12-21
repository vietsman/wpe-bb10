// Persistent chrome data (bookmarks, history, settings) in localStorage.
//
// The chrome origin is brochure://chrome, registered as a local scheme, so
// localStorage persists across launches in the engine's website data store.

function read(key, fallback) {
    try {
        const raw = localStorage.getItem('brochure.' + key);
        return raw ? JSON.parse(raw) : fallback;
    } catch (error) {
        return fallback;
    }
}

function write(key, value) {
    localStorage.setItem('brochure.' + key, JSON.stringify(value));
}

export function bookmarks() {
    return read('bookmarks', []);
}

export function isBookmarked(url) {
    return bookmarks().some((item) => item.url === url);
}

export function addBookmark(url, title) {
    if (!url)
        return;
    const list = bookmarks();
    if (list.some((item) => item.url === url))
        return;
    list.unshift({ url, title: title || url });
    write('bookmarks', list);
}

export function removeBookmark(url) {
    write('bookmarks', bookmarks().filter((item) => item.url !== url));
}

export function history() {
    return read('history', []);
}

export function addHistory(url, title) {
    if (!url)
        return;
    const list = history().filter((item) => item.url !== url);
    list.unshift({ url, title: title || url, time: Date.now() });
    write('history', list.slice(0, 500));
}

export function clearHistory() {
    write('history', []);
}

export function settings() {
    return read('settings', {});
}

export function getSetting(name, fallback) {
    const all = settings();
    return name in all ? all[name] : fallback;
}

export function setSetting(name, value) {
    const all = settings();
    all[name] = value;
    write('settings', all);
}
