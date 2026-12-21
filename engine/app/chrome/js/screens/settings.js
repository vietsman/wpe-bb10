// Settings screen: grouped toggles persisted by store.js.

import * as store from '../store.js';
import { screenHeader } from './shared.js';

const GROUPS = [
    {
        title: 'General',
        items: [
            { key: 'showTabBarButton', label: 'Show tab button', type: 'toggle', fallback: true },
            { key: 'searchEngine', label: 'Search engine', type: 'choice', choices: ['Bing', 'Google', 'DuckDuckGo'], fallback: 'Bing' },
        ],
    },
    {
        title: 'Privacy',
        items: [
            { key: 'doNotTrack', label: 'Send Do Not Track', type: 'toggle', fallback: false },
            { key: 'rememberHistory', label: 'Remember history', type: 'toggle', fallback: true },
        ],
    },
    {
        title: 'Developer',
        items: [
            { key: 'consoleLogging', label: 'Console logging', type: 'toggle', fallback: false },
        ],
    },
];

export function render() {
    const section = document.createElement('section');
    section.className = 'screen-body bb-light';
    section.append(screenHeader('Settings'));

    for (const group of GROUPS) {
        const heading = document.createElement('h2');
        heading.className = 'screen-group-title';
        heading.textContent = group.title;
        section.append(heading);

        const list = document.createElement('ul');
        list.className = 'screen-list';
        for (const item of group.items) {
            const li = document.createElement('li');
            li.className = 'screen-item';
            const label = document.createElement('span');
            label.className = 'screen-item-main';
            label.textContent = item.label;
            li.append(label);

            if (item.type === 'toggle') {
                const toggle = document.createElement('button');
                toggle.type = 'button';
                toggle.className = 'screen-toggle';
                const value = store.getSetting(item.key, item.fallback);
                toggle.dataset.value = String(value);
                toggle.setAttribute('aria-pressed', String(value));
                toggle.addEventListener('click', () => {
                    const next = toggle.dataset.value !== 'true';
                    toggle.dataset.value = String(next);
                    toggle.setAttribute('aria-pressed', String(next));
                    store.setSetting(item.key, next);
                });
                li.append(toggle);
            } else if (item.type === 'choice') {
                const select = document.createElement('select');
                select.className = 'screen-select';
                for (const choice of item.choices) {
                    const option = document.createElement('option');
                    option.value = choice;
                    option.textContent = choice;
                    if (store.getSetting(item.key, item.fallback) === choice)
                        option.selected = true;
                    select.append(option);
                }
                select.addEventListener('change', () => store.setSetting(item.key, select.value));
                li.append(select);
            }
            list.append(li);
        }
        section.append(list);
    }
    return section;
}
