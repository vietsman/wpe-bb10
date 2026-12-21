// Bookmarks screen: list of saved pages, tap to open, X to remove.

import * as store from '../store.js';
import * as tabs from '../tabs.js';
import { close } from '../screens.js';

function header(title) {
    const element = document.createElement('header');
    element.className = 'screen-header';
    const back = document.createElement('button');
    back.className = 'screen-back';
    back.type = 'button';
    back.textContent = '\u2039';
    back.setAttribute('aria-label', 'Back');
    back.addEventListener('click', close);
    element.append(back);
    const heading = document.createElement('h1');
    heading.textContent = title;
    element.append(heading);
    return element;
}

export function render() {
    const section = document.createElement('section');
    section.className = 'screen bb-light';
    section.append(header('Bookmarks'));

    const list = document.createElement('ul');
    list.className = 'screen-list';
    const items = store.bookmarks();
    if (!items.length) {
        const empty = document.createElement('li');
        empty.className = 'screen-empty';
        empty.textContent = 'No bookmarks yet.';
        list.append(empty);
    }
    for (const bookmark of items) {
        const item = document.createElement('li');
        item.className = 'screen-item';
        item.dataset.url = bookmark.url;

        const label = document.createElement('button');
        label.className = 'screen-item-main';
        label.type = 'button';
        const title = document.createElement('span');
        title.className = 'screen-item-title';
        title.textContent = bookmark.title || bookmark.url;
        const url = document.createElement('span');
        url.className = 'screen-item-sub';
        url.textContent = bookmark.url;
        label.append(title, url);
        label.addEventListener('click', () => {
            const tab = tabs.active();
            if (tab)
                tabs.load(tab.id, bookmark.url);
            else
                tabs.create(bookmark.url);
            close();
        });
        item.append(label);

        const remove = document.createElement('button');
        remove.className = 'screen-item-action';
        remove.type = 'button';
        remove.textContent = '\u2715';
        remove.setAttribute('aria-label', 'Remove bookmark');
        remove.addEventListener('click', () => {
            store.removeBookmark(bookmark.url);
            item.remove();
        });
        item.append(remove);
        list.append(item);
    }
    section.append(list);
    return section;
}
