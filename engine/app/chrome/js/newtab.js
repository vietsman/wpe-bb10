// New-tab page: shortcut grid and recent tabs.
//
// Shown when the active tab has no page yet. Shortcuts and recents are
// placeholder data for now; Phase 3 wires bookmarks/history into it.

import * as tabs from './tabs.js';

const SHORTCUTS = [
    { label: 'Bookmarks', icon: 'assets/ic_bookmarks.png' },
    { label: 'History', icon: 'assets/ic_history.png' },
    { label: 'Downloads', icon: 'assets/ic_downloads.png' },
    { label: 'Settings', icon: 'assets/ic_settings.png' },
];

let section;
let recent;

function show(visible) {
    if (!section)
        return;
    section.hidden = !visible;
    document.documentElement.dataset.newtab = visible ? 'shown' : 'hidden';
}

function renderShortcuts() {
    const grid = document.getElementById('newtab-shortcuts');
    if (!grid)
        return;
    grid.textContent = '';
    for (const shortcut of SHORTCUTS) {
        const tile = document.createElement('button');
        tile.className = 'newtab-shortcut';
        tile.type = 'button';
        const icon = document.createElement('img');
        icon.src = shortcut.icon;
        icon.alt = '';
        tile.append(icon);
        const label = document.createElement('span');
        label.textContent = shortcut.label;
        tile.append(label);
        grid.append(tile);
    }
}

function renderRecent() {
    if (!recent)
        return;
    recent.textContent = '';
    for (const tab of tabs.all()) {
        if (!tab.url)
            continue;
        const item = document.createElement('li');
        item.textContent = tab.title || tab.url;
        recent.append(item);
    }
}

export function init() {
    section = document.getElementById('newtab');
    recent = document.getElementById('newtab-recent');
    renderShortcuts();
    const render = () => {
        const tab = tabs.active();
        show(!tab || !tab.url);
        renderRecent();
    };
    tabs.onChange(render);
    render();
}
