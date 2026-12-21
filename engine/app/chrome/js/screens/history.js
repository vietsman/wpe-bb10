// History screen: recently visited pages, newest first.

import * as store from '../store.js';
import * as tabs from '../tabs.js';
import { close } from '../screens.js';
import { screenHeader, emptyState } from './shared.js';

export function render() {
    const section = document.createElement('section');
    section.className = 'screen-body bb-light';
    section.append(screenHeader('History'));

    const items = store.history();
    if (!items.length) {
        section.append(emptyState('No history yet.'));
        return section;
    }

    const clear = document.createElement('button');
    clear.type = 'button';
    clear.className = 'screen-clear';
    clear.textContent = 'Clear history';
    clear.addEventListener('click', () => {
        store.clearHistory();
        section.querySelector('.screen-list')?.remove();
        section.append(emptyState('No history yet.'));
    });
    section.append(clear);

    const ul = document.createElement('ul');
    ul.className = 'screen-list';
    for (const entry of items) {
        const li = document.createElement('li');
        li.className = 'screen-list-item';

        const label = document.createElement('button');
        label.type = 'button';
        label.className = 'screen-list-button';
        label.textContent = entry.title || entry.url;
        label.addEventListener('click', () => {
            const tab = tabs.active();
            if (tab)
                tabs.load(tab.id, entry.url);
            else
                tabs.create(entry.url);
            close();
        });
        li.append(label);
        ul.append(li);
    }
    section.append(ul);
    return section;
}
