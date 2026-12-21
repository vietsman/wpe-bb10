// Screen stack: full-page layers opened from the tabbar, new-tab page or
// overflow menu. Each screen is a lazily imported module with a render()
// that returns an element.

const screens = {
    bookmarks: () => import('./screens/bookmarks.js'),
    history: () => import('./screens/history.js'),
    downloads: () => import('./screens/downloads.js'),
    settings: () => import('./screens/settings.js'),
    private: () => import('./screens/private.js'),
};

let container;
const stack = [];

export async function open(name) {
    const load = screens[name];
    if (!load)
        return null;
    const module = await load();
    if (!container)
        container = document.getElementById('content');
    const element = module.render();
    element.classList.add('screen');
    element.dataset.screen = name;
    container.append(element);
    stack.push(element);
    document.documentElement.dataset.screen = name;
    return element;
}

export function close() {
    const element = stack.pop();
    if (element)
        element.remove();
    document.documentElement.dataset.screen = stack.length
        ? stack[stack.length - 1].dataset.screen
        : 'none';
}

export function depth() {
    return stack.length;
}
