// Tabbar panel: app menu entries plus the tab list.

import * as tabs from './tabs.js';

let panel;
let scrim;
let list;

function render() {
    if (!list)
        return;
    list.textContent = '';
    for (const tab of tabs.all()) {
        const row = document.createElement('button');
        row.className = 'tab-row' + (tab.id === tabs.activeTabId() ? ' selected' : '');
        row.type = 'button';
        row.dataset.tabId = String(tab.id);

        const title = document.createElement('span');
        title.className = 'tab-row-title';
        title.textContent = tab.title || 'New Tab Page';
        row.append(title);

        const url = document.createElement('span');
        url.className = 'tab-row-url';
        url.textContent = tab.url || '';
        row.append(url);

        const close = document.createElement('span');
        close.className = 'tab-row-close';
        close.textContent = '\u2715';
        close.addEventListener('click', (event) => {
            event.stopPropagation();
            tabs.close(tab.id);
        });
        row.append(close);

        row.addEventListener('click', () => {
            tabs.activate(tab.id);
            hide();
        });
        list.append(row);
    }
}

export function show() {
    render();
    panel.classList.add('open');
    scrim.hidden = false;
    document.documentElement.dataset.tabbar = 'open';
}

export function hide() {
    panel.classList.remove('open');
    const overflowOpen = document.getElementById('overflow-menu')?.classList.contains('open');
    if (!overflowOpen)
        scrim.hidden = true;
    document.documentElement.dataset.tabbar = 'closed';
}

export function toggle() {
    if (panel.classList.contains('open'))
        hide();
    else
        show();
}

export function init() {
    panel = document.getElementById('tabbar');
    scrim = document.getElementById('scrim');
    list = document.getElementById('tabbar-tabs');
    scrim.addEventListener('click', hide);
    document.getElementById('tabbar-add').addEventListener('click', () => {
        tabs.create('');
        hide();
    });
    const menu = document.getElementById('tabbar-menu');
    menu.addEventListener('click', (event) => {
        const button = event.target.closest('button');
        if (!button)
            return;
        if (button.dataset.action === 'new-tab')
            tabs.create('');
        else if (button.dataset.screen)
            import('./screens.js').then((screens) => screens.open(button.dataset.screen));
        hide();
    });
    tabs.onChange(render);
    hide();
}
