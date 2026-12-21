// Overflow menu (right-side panel) and scrim coordination.

import * as screens from './screens.js';
import * as tabs from './tabs.js';
import * as store from './store.js';
import { post } from './bridge.js';

let menu;
let scrim;

export function show() {
    menu.classList.add('open');
    scrim.hidden = false;
    document.documentElement.dataset.overflow = 'open';
}

export function hide() {
    menu.classList.remove('open');
    if (!document.getElementById('tabbar')?.classList.contains('open'))
        scrim.hidden = true;
    document.documentElement.dataset.overflow = 'closed';
}

export function toggle() {
    if (menu.classList.contains('open'))
        hide();
    else
        show();
}

function action(name) {
    const tab = tabs.active();
    switch (name) {
    case 'find':
        import('./find.js').then((find) => find.show());
        break;
    case 'bookmark':
        if (tab && tab.url) {
            store.addBookmark(tab.url, tab.title);
            import('./toast.js').then((toast) => toast.show('Bookmark added'));
        }
        break;
    case 'reload':
        if (tab)
            post('reload', tab.id);
        break;
    case 'stop':
        if (tab)
            post('stop', tab.id);
        break;
    default:
        break;
    }
}

export function init() {
    menu = document.getElementById('overflow-menu');
    scrim = document.getElementById('scrim');
    document.getElementById('overflow-button').addEventListener('click', toggle);
    menu.addEventListener('click', (event) => {
        const button = event.target.closest('button');
        if (!button)
            return;
        hide();
        if (button.dataset.screen)
            screens.open(button.dataset.screen);
        else if (button.dataset.action)
            action(button.dataset.action);
    });
    scrim.addEventListener('click', () => {
        hide();
        document.getElementById('tabbar')?.classList.remove('open');
        document.documentElement.dataset.tabbar = 'closed';
    });
    hide();
}
